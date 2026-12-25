# plan.md – tuning-sim

Dieser Plan beschreibt das gesamte Projekt: Ziel, Architektur, Tools, Schnittstellen, Implementierungsansatz und die Iterationen mit Prioritäten und Abnahmekriterien. Claude Code liest ihn zu Beginn jeder Session und arbeitet danach. Die Theorie und Mathematik stehen in `docs/research.md`. Hier steht, **was** gebaut wird und **wie**, dort steht, **warum es physikalisch so funktioniert**.

---

## 1. Ziel und Prioritäten

Ein Desktop-Simulator, mit dem ich Motor-Tuning lerne, ohne an einem echten Auto zu schrauben.

| Prio | Ziel | Bedeutung |
|---|---|---|
| **P1** | Nachvollziehbare Physik | ECU-Kennfelder, Luft/Kraftstoff, Zündung, Turbo, Dyno verhalten sich plausibel und erklärbar |
| **P1** | Realistischer Motorsound | Zylinderzahl, Zündfolge und Auspuff hörbar; Tuning (Last, Zündung, Boost) verändert den Klang |
| **P2** | Coole UI | Gauges (Drehzahl, Boost, Lambda, Temperaturen), editierbare ECU-Tabellen (Heatmap + 3D), Dyno-Graphen vorher/nachher |
| **P2** | Aufladung | Turbo (inkl. Pfeifen, BOV, Verdichterpumpen) und Kompressor/Supercharger (inkl. Heulen) |
| **P3** | Antriebsstrang | Getriebe, Kupplung, Fahrzeug, Rollenprüfstand; Launch Control, Flat Shift, Pops & Bangs |
| **P3** | Desktop-App | Installierbares Paket mit Tauri v2 |
| **P4** | Extras | Einfaches 3D-Auto, .msq-Import (TunerStudio), mehrere Motor-Presets |

**Nicht-Ziele:** kein Fahrspiel mit Strecke, keine physikalisch exakte Ingenieurssoftware, kein Ersatz für echtes Tuning. Ein Tune, der hier funktioniert, ist keine Freigabe für ein echtes Auto.

**Leitprinzip:** Jede Iteration liefert etwas Sicht- oder Hörbares. Pro Iteration kommt höchstens **eine** neue Hauptdisziplin dazu (z. B. nicht gleichzeitig Audio-DSP und React lernen).

---

## 2. Architektur

### 2.1 Stil

- **Monorepo**, **hexagonale Architektur** (Ports & Adapters). Eine Anwendung, zwei Prozesse (simcore + UI), kein Microservice.
- Die Abhängigkeit zeigt nach innen: `domain` kennt nichts von Audio, Netzwerk oder Dateien. Adapter implementieren Ports.
- simcore ist ein eigenständiger Headless-Prozess. Die WebSocket-Schnittstelle ist **dauerhaft**, kein Provisorium. Tauri startet simcore später als Sidecar.

```
┌──────────────────────── simcore (C++-Prozess) ────────────────────────┐
│ domain/    Motor-MVM, ECU (Tabellen, Regler), Aufladung, Antrieb,      │
│            Dyno, Klopfmodell — reine Logik, keine I/O                  │
│ acoustic/  Kurbelwinkel-Ereignisse, Abgasimpulse, Wellenleiter-Auspuff,│
│            Faltung, Lader-Geräusche — läuft im Audio-Takt              │
│ ports/     IAudioSink, IStatePublisher, ICommandSource,                │
│            IEngineRepository, ITableRepository, IClock                 │
│ adapters/  MiniaudioSink, WebSocketServer, JsonFileRepository          │
│ app/       main(): Threads, Simulationsschleife, Verdrahtung           │
└────────────────────────────────────────────────────────────────────────┘
        ▲ WebSocket ws://127.0.0.1:47800 (JSON, Protokoll v1)
        ▼
┌──────────────── ui (React/TS im Browser, später in Tauri) ─────────────┐
│ Gauges · Tabelleneditor (Heatmap/3D) · Dyno-Graph · Steuerung · 3D-Auto │
└─────────────────────────────────────────────────────────────────────────┘
```

### 2.2 Threads in simcore

| Thread | Takt | Aufgabe |
|---|---|---|
| Simulation | 1 kHz fix (Δt = 1 ms) | Mean-Value-Modell, ECU, Regler, Aufladung, Antrieb, Dyno |
| Audio | 48 kHz (Callback von miniaudio, Puffer 256–512 Frames) | Kurbelwinkel integrieren, Impulse erzeugen, Auspuff, Mix |
| Netzwerk | ereignisgesteuert, Zustand mit 60 Hz senden | Befehle empfangen, Zustand/Ergebnisse senden |

**Kommunikation zwischen Threads:**
- Simulation → Audio: Struktur `AcousticParams` (Drehzahl, Last pro Zylinder, Zündwinkel, Lambda, Ladedruck, Laderdrehzahl, Flags wie Zündunterbrechung) über atomare Werte bzw. einen Double-Buffer mit atomarem Index. Der Audio-Thread interpoliert zwischen Updates, damit nichts knackt.
- Netzwerk → Simulation: Befehle in eine lock-freie Queue (SPSC). Die Simulation liest sie am Anfang jedes Schritts.
- Simulation → Netzwerk: Zustands-Snapshot per Double-Buffer.
- Der Audio-Callback alloziert nie, sperrt nie, macht kein I/O.

### 2.3 Simulationsschleife

- Fester Zeitschritt mit Akkumulator («Fix Your Timestep»). Echtzeit-Modus und «so schnell wie möglich»-Modus (für Dyno-Sweeps in Tests und für Golden Files).
- Determinismus: gleiche Eingaben → gleiche Ausgaben. Zufallszahlen (Zyklusschwankungen) nur mit festem Seed.
- Integrator: zuerst explizites Euler. Wechsel auf semi-implizites Euler oder RK4, wo Steifigkeit Probleme macht (Kupplung, Saugrohr) – siehe `research.md` §9.

---

## 3. Tools und Stack

| Bereich | Wahl | Hinweis |
|---|---|---|
| C++ | C++20 | MSVC / Clang / GCC aktuell |
| Build | CMake ≥ 3.25 mit `CMakePresets.json`, Ninja | Root-`CMakeLists.txt` bindet `core/` ein, damit CLion das Repo-Root öffnen kann |
| C++-Abhängigkeiten | CMake `FetchContent` | vcpkg nur nach Rückfrage |
| C++-Tests | doctest **oder** Catch2 v3 | Entscheid in Iteration 1 (ADR) |
| Audio-I/O | miniaudio | Single-Header, Public Domain/MIT-0 |
| JSON (C++) | nlohmann/json | MIT |
| WebSocket (C++) | Entscheid in Iteration 4 (ADR) | Kandidaten: IXWebSocket, uWebSockets, Boost.Beast |
| Lock-freie Queue | eigene SPSC-Ringpuffer-Klasse (Lernziel) | alternativ readerwriterqueue (BSD) |
| Python | 3.12+, numpy, matplotlib, pytest, ruff | in `lab/.venv` |
| UI | TypeScript (strict), React, Vite, Tailwind | ESLint + Prettier |
| Graphen | uPlot | Dyno-Kurven, Live-Zeitreihen |
| Gauges | eigenes SVG | Lernziel, volle Kontrolle über den Look |
| ECU-Tabellen | eigene Canvas-Heatmap-Komponente | zentrales Element, selbst bauen |
| 3D | three.js + react-three-fiber | 3D-Kennfeld, später Auto |
| Desktop | Tauri v2, simcore als Sidecar | Rust nur für Tauri-Hülle, kein FFI |
| IDE | CLion (C++), IntelliJ Ultimate (TS, Python) | |
| Formatierung | clang-format, Prettier, ruff | |

---

## 4. Repo-Struktur

```
tuning-sim/
├── CLAUDE.md
├── README.md
├── THIRD_PARTY_NOTICES.md
├── CMakeLists.txt            # Root: add_subdirectory(core)
├── CMakePresets.json
├── .gitignore  .editorconfig  .clang-format
├── docs/
│   ├── plan.md               # dieses Dokument
│   ├── research.md           # Physik, Mathematik, Quellen
│   ├── setup.md              # Tools + Versionen des Systems
│   ├── interface.md          # WebSocket-Protokoll (ab Iteration 4)
│   └── adr/                  # Architecture Decision Records
├── core/
│   ├── CMakeLists.txt
│   ├── include/simcore/      # öffentliche Header
│   ├── src/
│   │   ├── domain/           # engine/, ecu/, boost/, drivetrain/, dyno/, common/
│   │   ├── acoustic/
│   │   ├── ports/
│   │   ├── adapters/
│   │   └── app/
│   ├── tests/
│   └── spikes/               # Wegwerf-Experimente (z. B. sound_spike)
├── lab/
│   ├── pyproject.toml
│   ├── src/tuning_lab/
│   ├── notebooks/
│   └── tests/
├── ui/                       # Vite-Projekt
└── shared/
    ├── engines/              # Motordefinitionen (JSON)
    ├── tables/               # ECU-Tabellen (JSON)
    ├── impulses/             # Impulsantworten (WAV) für Auspuff
    └── golden/               # Referenzdaten aus lab/ für C++-Tests
```

---

## 5. Datenmodelle

### 5.1 ECU-Tabelle (JSON)

Angelehnt an TunerStudio (Achsen-Bins plus Wertefeld), damit später ein .msq-Import einfach ist.

```json
{
  "id": "ve",
  "name": "Volumetric Efficiency",
  "unit": "%",
  "xAxis": { "name": "rpm", "unit": "1/min", "bins": [800, 1200, ...] },
  "yAxis": { "name": "map", "unit": "kPa",  "bins": [20, 30, ...] },
  "values": [[...], [...]],
  "min": 0, "max": 150
}
```

`values[y][x]`. Bins streng monoton steigend. Interpolation bilinear, an den Rändern geklemmt (`research.md` §2.3).

**Tabellen der ECU (Endausbau):**

| id | Achsen | Einheit | ab Iteration |
|---|---|---|---|
| `ve` | rpm × MAP | % | 2 |
| `lambdaTarget` | rpm × MAP | λ | 2 |
| `ignition` | rpm × MAP | °v. OT | 2 |
| `ignitionMbt` (Modell, nicht ECU) | rpm × MAP | °v. OT | 2 |
| `boostTarget` | rpm × Gaspedal | kPa abs | 8 |
| `wastegateDuty` (Open Loop) | rpm × Boost-Ziel | % | 8 |
| `iatIgnitionCorrection` | IAT | ° | 8 |
| `launchRpm`, `flatShiftCut`, `overrunPops` | 1D/Skalar | – | 10 |

### 5.2 Motordefinition (JSON)

`shared/engines/<id>.json`: Name, Zylinderzahl, Layout (`inline`, `v`, `boxer`), Bankwinkel, Bohrung, Hub, Pleuellänge, Verdichtung, Zündfolge, Zündwinkel-Abstände (Grad KW je Zylinder), Steuerzeiten (EVO/EVC/IVO/IVC), Drehzahlgrenze, Trägheitsmoment Kurbeltrieb + Schwungrad, Saugrohrvolumen, Drosselklappendurchmesser, Auspuffgeometrie (Rohrlängen und -durchmesser je Zylinder, Sammler, Endrohr, Schalldämpfer-IR), optional Lader. Alle Werte, die geschätzt sind, mit `"_assumption": "..."` kommentiert.

**Presets (Endausbau):** `i4_20_na`, `i4_20_turbo`, `i6_30_na` (Referenz), `i6_30_turbo`, `v8_50_crossplane_na`, `v8_50_flatplane_na`, `v8_62_supercharged`, `boxer4_20_turbo` (ungleiche Krümmer).

### 5.3 Zustand (`EngineState`)

`t_s, rpm, throttle, pedal, map_kPa, boost_kPa, iat_C, lambda, lambdaTarget, ignition_deg, knockIndex, knockRetard_deg, torque_Nm, power_kW, airflow_kg_s, fuelflow_kg_s, egt_C, turboRpm, wastegateDuty, bovOpen, superchargerRpm, gear, clutch, vehicleSpeed_kmh, wheelTorque_Nm, dynoMode, cutActive`.

---

## 6. Schnittstelle simcore ↔ UI (Protokoll v1)

Details und Beispiele kommen in Iteration 4 nach `docs/interface.md`. Grundsätze:

- WebSocket, nur `127.0.0.1`, Port 47800 (konfigurierbar).
- Hülle: `{ "v": 1, "type": "<typ>", "id": "<optional, für Antworten>", "payload": { ... } }`
- **simcore → UI:** `hello` (Version, Motor, Tabellenliste), `state` (60 Hz), `dynoProgress`, `dynoResult` (Arrays rpm/torque/power/lambda/boost/afr), `table`, `ack`, `error`.
- **UI → simcore:** `setPedal`, `setDynoMode` (`free` | `holdRpm` | `sweep`), `startSweep {rpmFrom, rpmTo, rate_rpm_s, pedal}`, `stopSweep`, `getTable {id}`, `setTableCells {id, cells:[{x,y,value}]}`, `setTable`, `loadEngine {id}`, `saveTune`, `loadTune`, `setAudio {volume, mute}`, später `shift {gear}`, `setClutch`.
- JSON zuerst (im Browser debugbar). Binärformat (MessagePack) nur, wenn messbar nötig.
- Die UI hat einen **Fake-Modus** (lokaler Datengenerator mit derselben Schnittstelle), damit sie ohne simcore entwickelt werden kann.

---

## 7. Implementierungsansatz je Bereich

Kurz, was gebaut wird. Formeln: siehe `research.md`.

**Tabellen (`domain/ecu/Table1D`, `Table2D`):** Werttyp, unveränderliche Achsen, binäre Suche nach dem Bin, bilineare Interpolation, Klemmung. Aus JSON ladbar. Gründlich getestet (exakt an Stützstellen, Mitte, Ränder, Monotonie).

**Motor-MVM (`domain/engine`):** Saugrohr-Füllmodell (Drosselklappe als Blende, `research.md` §2.5), Luftmasse aus VE × Dichte × Hubraum, Kraftstoff aus Lambda, indiziertes Moment mit Zündwirkungsgrad und Lambda-Faktor, Reibung und Pumpverluste, Drehdynamik. Abgastemperatur grob (für Turbo und Sound).

**ECU (`domain/ecu`):** Speed-Density-Logik wie bei Speeduino/rusEFI (nur Konzepte!): Last = MAP, liest VE/Lambda/Zündung, berechnet Einspritzmenge, Drehzahlbegrenzer (Zünd- oder Kraftstoffunterbrechung), Schubabschaltung. Später Boost-Regelung (Open Loop + PID), Klopfregelung, Launch/Flat Shift/Pops.

**Dyno (`domain/dyno`):** Motorprüfstand als Bremse mit PID-Regler auf Solldrehzahl (`holdRpm`) bzw. Rampe (`sweep`). Messwerte gefiltert, Ergebnis als Kurve. Später Rollenprüfstand mit Rollenträgheit (Iteration 10).

**Akustik (`acoustic/`):** siehe `research.md` §6. Kurbelwinkel im Audio-Takt integrieren, an jedem Auslass-Öffnen einen bandbegrenzten Impuls mit Amplitude aus Zylinderdruck/Last erzeugen, pro Krümmerrohr eine Verzögerungsleitung mit Reflexion und Verlusten, Sammler, Endrohr, Faltung mit Impulsantwort, leichte Zyklusschwankungen, Ansaugrauschen, später Mechanik-Anteil, Lader-Töne, BOV, Fehlzündungen.

**Aufladung (`domain/boost`):** Turbo: Verdichter- und Turbinenkennfeld (zuerst analytisch), Wellendynamik, Wastegate, Ladeluftkühler, BOV, Surge-Erkennung. Kompressor: Roots/Schraube (Verdränger) und Zentrifugal, mechanisch angetrieben, Antriebsleistung vom Kurbelmoment abgezogen, Bypass-Ventil.

**Antrieb (`domain/drivetrain`):** Getriebe (Übersetzungen), Achse, Kupplung (Zustandsautomat haftend/gleitend/offen), Fahrzeug (Masse, Rad, Luft- und Rollwiderstand).

**UI:** Layout «Cockpit» (Gauges oben, Tabelleneditor links, Dyno-Graph rechts, Steuerleiste unten). Dunkles Motorsport-Design, einheitliche Farbskala für Heatmaps. Tabelleneditor: Mehrfachauswahl, +/− Schritte, Bereich setzen, glätten, Interpolieren zwischen Ecken, Rückgängig, Live-Cursor (aktuelle Zelle des Motors), Vergleich mit gespeichertem Tune.

---

## 8. Iterationen

Status: ⬜ offen · 🟨 in Arbeit · ✅ fertig. Claude aktualisiert die Spalte am Ende jeder Iteration.

| # | Iteration | Prio | Neue Disziplin | Status |
|---|---|---|---|---|
| 0 | Repo-Bootstrap | P1 | Git/CMake-Grundlagen | ✅ |
| 1 | Toolchain und Skelette | P1 | Testframeworks | ✅ |
| 2 | Python-MVM und Dyno | P1 | Numerik/Physik | ✅ |
| 3 | Sound-Spike in C++ | P1 | Audio-DSP | ✅ |
| 4 | simcore: MVM-Port, Tabellen, WebSocket | P1 | modernes C++ | ✅ |
| 5 | UI: Cockpit mit Fake-Daten | P2 | React | ✅ |
| 6 | UI ↔ simcore live | P2 | Integration | ✅ |
| 7 | Sound an simcore koppeln | P1 | Echtzeit-Threads | ✅ |
| 7b | Pops & Bangs im Schub (vorgezogen aus 10) | P1 | – | ✅ |
| 7c | 2-Step im Stand (vorgezogen aus 10) | P1 | – | ✅ |
| 10a | Protokoll-Vertrag und vereinbarte State-Felder (Vorbereitung 8/10) | P2 | – | ✅ |
| 8 | Turbo + Klopfen + Turbo-Sound | P2 | Regelungstechnik | ✅ |
| 9 | Kompressor/Supercharger | P2 | – | ✅ |
| 10 | Antriebsstrang, Rollenprüfstand, Launch/Flat Shift/Pops | P3 | – | ✅ |
| 10b | Bremse, Leertaste scrollt nicht mehr (Wunsch des Nutzers) | P3 | – | ✅ |
| 11 | Zylinderaufgelöstes 0D-Modell (Sound v2) | P1 | Thermodynamik | ✅ |
| 12 | Tauri-Desktop-App | P3 | Tauri/Rust-Basis | ✅ |
| 13 | 3D-Kennfeld, 3D-Auto, .msq-Import, Presets | P4 | three.js | ✅ |
| 14 | Kaltstart, Motortemperatur | – | ECU-Funktion | ✅ |
| 15 | Abgassystem | – | Akustische Filter | ✅ |
| 16 | Feinschliff: Neustart, Flat-Shift-Knaller | – | Überwachung (Supervisor) | ✅ |

### Iteration 0 – Repo-Bootstrap
**Ziel:** Repo mit Struktur und Dokumenten existiert lokal und auf GitHub, CLion kann das Root öffnen.
- Systemprüfung (git, gh, cmake, ninja, Compiler), Ergebnis in `docs/setup.md`.
- Ordnerstruktur aus §4 (leere Ordner mit `.gitkeep`).
- `.gitignore`, `.editorconfig`, `.clang-format`, `README.md`, `THIRD_PARTY_NOTICES.md` (Vorlage).
- Root-`CMakeLists.txt` + `CMakePresets.json` (debug/release, Ninja), `core/CMakeLists.txt` mit einem minimalen Programm `simcore` (gibt Version aus). Keine Abhängigkeiten.
- `git init -b main`, erster Commit, GitHub-Repo anlegen, Push. (Umgesetzt: öffentlich auf Wunsch des Nutzers, github.com/dev-mca/tuning-sim)
**Abnahme:** `cmake --preset debug && cmake --build --preset debug` läuft (falls Tools vorhanden); Repo auf GitHub sichtbar; CLion lädt das Projekt ohne Fehler.

### Iteration 1 – Toolchain und Skelette
- C++: Testframework per FetchContent (ADR: doctest vs. Catch2), ein Beispieltest, `ctest`-Preset. Warnungen hoch, clang-format.
- Python: `lab/.venv`, `pyproject.toml` (numpy, matplotlib, pytest, ruff), Beispieltest.
- UI: Vite + React + TS (strict) + Tailwind + ESLint/Prettier, Startseite «tuning-sim».
- Build-/Test-Befehle in `CLAUDE.md` eintragen.
- Optional: GitHub Actions CI für alle drei Teile (nur nach Rückfrage).
**Abnahme:** `ctest`, `pytest`, `npm run build` und `npm run dev` grün bzw. lauffähig.
**Umgesetzt (2026-11-18):** doctest 2.5.3 (ADR 0002), `lab/` mit hatchling + ruff + pytest, UI mit Vite 8 / React 19 / TS 6 strict / Tailwind v4 / ESLint `strictTypeChecked` / Prettier. CI per GitHub Actions eingerichtet (vom Nutzer bestätigt). Versionen in `docs/setup.md`.

### Iteration 2 – Python-MVM und Dyno (Referenzmotor `i6_30_na`)
- `shared/engines/i6_30_na.json` (2,998 l, Bohrung 84 mm, Hub 90 mm, ε ≈ 10,2, Zündfolge 1-5-3-6-2-4, Drehzahlgrenze 7000/min; Annahmen markiert).
- Tabellen `ve`, `lambdaTarget`, `ignition`, `ignitionMbt` als JSON (16 × 16), plausible Startwerte.
- `Table2D` in Python, Saugrohrmodell, MVM, Reibung, Drehdynamik, Dyno (`holdRpm`, `sweep`).
- Plots: Moment und Leistung über Drehzahl; Vergleich Serie vs. Zündung −5° vs. +3°; Lambda 0,85 vs. 1,0.
- Golden File `shared/golden/i6_30_na_sweep.csv` (mit Einheiten im Kopf).
- Tests: Interpolation, Einheiten, Grössenordnungen (Spitzenmoment ca. 280–330 Nm, Spitzenleistung ca. 190–230 kW, BMEP ≤ 13,5 bar).
**Abnahme:** Kurven plausibel, Effekt von Zündung und Lambda sichtbar, Tests grün.
**Umgesetzt (2026-11-18):** 304 Nm / 196 kW / bmep 12,8 bar / EGT ≈ 785 °C. Zündung −5°: −3 % Moment, EGT +25 °C; λ 1,0 statt 0,88: −4 %; ECU-VE −10 % → λ gemessen 0,98. Zusätzlich zum Plan: Nebenaggregate-Moment (T_aux) und Leerlauf-Momentenreserve in der Zündtabelle, damit der Motor frei bei ~765/min / 30 kPa läuft. Hubraum aus Geometrie 2,993 l. 61 Tests. Plots per `python -m tuning_lab.report`.

### Iteration 3 – Sound-Spike in C++ (`core/spikes/sound_spike`)
- miniaudio per FetchContent, 48 kHz.
- Kurbelwinkelintegration im Audio-Callback, Ereignisse pro Zylinder nach Zündfolge/-abständen, bandbegrenzte Impulse, Wellenleiter pro Krümmerrohr, Sammler, Endrohr, Tiefpass, einfache Faltung (kurze synthetische IR), Zyklusschwankungen.
- Konsole: Drehzahl ±, Last 0–1, Layout I4 / I6 / V8 crossplane / V8 flatplane, WAV-Export 10 s.
- ADR zum Sound-Ansatz.
**Abnahme:** I4, I6, V8 crossplane klar unterscheidbar; glitchfreie Drehzahländerung; WAV-Dateien zum Vergleich.
**Umgesetzt (2026-11-18):** ADR 0003. Unterscheidbarkeit objektiv per Ordnungsanalyse getestet (I4: 98 % auf Ordnung 2; I6: Ordnung 3 dominiert; V8-Bank flatplane 96 % auf geraden Ordnungen, crossplane nur 60 % → halbe Ordnungen). Glitch-Tests für Hochdrehen, Gas weg und Layoutwechsel (80-ms-Überblendung). V8 mit getrennten Bänken in Stereo. WAVs per `sound_spike --export <dir>` (nicht im Repo, da generiert). Release rendert ~50× Echtzeit. Live-Wiedergabe über das Audiogerät vom Nutzer noch anzuhören.

### Iteration 4 – simcore: MVM-Port, Tabellen, WebSocket
- `Table1D/2D`, Motor-MVM, ECU-Grundlogik, Dyno in C++ (domain/), sauber hinter Ports.
- Golden-File-Test gegen Iteration 2 (Toleranz z. B. ±1 %).
- Simulationsschleife mit festem Zeitschritt, Echtzeit- und Schnellmodus.
- CLI: `simcore --engine i6_30_na --sweep 1000 7000` gibt CSV aus.
- WebSocket-Server (ADR zur Bibliothek), Protokoll v1 in `docs/interface.md`, `state` mit 60 Hz, Befehle `setPedal`, `startSweep`, `getTable`, `setTableCells`.
**Abnahme:** Golden-Test grün; mit `wscat` oder einer kleinen HTML-Testseite sichtbar, dass `state` kommt und Befehle wirken.
**Umgesetzt (2026-11-18):** Golden-Test exakt (Toleranz 1e-6 statt ±1 %). ADR 0004 (IXWebSocket). Protokoll v1 in `docs/interface.md` mit `setPedal`, `startSweep`, `stopSweep`, `getTable`, `setTableCells`; `hello`, `state` (60 Hz), `dynoProgress`, `dynoResult`, `table`, `ack`, `error`. Eigene SPSC-Queue + Triple Buffer zwischen Netzwerk- und Simulationsthread. Testseite `core/tools/ws_test.html` und automatischer End-to-End-Test (echter WebSocket-Client). Table1D implementiert, aber noch ungenutzt (ab Iteration 8). 67 C++-Tests.

### Iteration 5 – UI: Cockpit mit Fake-Daten
- Layout, Designsystem (Farben, Schrift, Heatmap-Skala).
- Gauges: Drehzahl (mit Begrenzer-Zone), Boost/MAP, Lambda/AFR, IAT, Zündwinkel. Nadel-Glättung mit `requestAnimationFrame`.
- Tabelleneditor (Canvas-Heatmap) mit Auswahl, ±, Glätten, Rückgängig, Live-Cursor.
- Dyno-Graph mit uPlot, Overlay mehrerer Läufe.
- Fake-Datenquelle mit derselben Schnittstelle wie der WebSocket-Client.
**Abnahme:** Cockpit sieht gut aus, alles bewegt sich flüssig, Tabellen editierbar.
**Umgesetzt (2026-11-19):** ADR 0005. Port `SimSource` mit `FakeSimSource` (Protokoll v1, asynchron, Daten aus `shared/`: Tabellen, Motor, Golden File). Eigener `SimStore` mit `useSyncExternalStore`; 60-Hz-Zustand ausserhalb von React, Nadeln und Live-Cursor per `requestAnimationFrame`. Gauges: Drehzahl (Warn- und Begrenzerzone, LIMIT-/DYNO-Anzeige), MAP (+ Boost in bar), Lambda (+ AFR, «CUT» bei Schubabschaltung), Zündung, IAT, EGT, dazu Digitalwerte. Tabelleneditor: Canvas-Heatmap (einfarbige Skala), Maus- und Tastaturauswahl, ±, grosse Schritte, Glätten, Ecken interpolieren, Wert setzen, Undo/Redo, Markierung geänderter Zellen, Live-Cursor mit Spur. Dyno: zwei uPlot-Graphen (Moment, Leistung) mit gekoppeltem Cursor statt doppelter Y-Achse, bis 8 Läufe im Overlay mit Spitzenwerten und Differenz. Zusätzlich zum Plan: Vitest (95 Tests) und Test-Schritt in CI. Fake-Dyno skaliert nur die Golden-Kurve (Zündungs- und Lambda-Faktor), echte Wirkung ab Iteration 6.

### Iteration 6 – UI ↔ simcore live
- WebSocket-Client mit Reconnect, Umschalten Fake/Live.
- Tabellenänderung → simcore → neuer Sweep → neue Kurve im Overlay.
- Tune speichern/laden (JSON).
**Abnahme:** Zelle in der Zündtabelle ändern, Sweep starten, Unterschied in der Kurve sehen.
**Umgesetzt (2026-11-19):** ADR 0006. `WebSocketSimSource` (Reconnect mit Backoff, Prüfung jedes Frames), Umschalter Live/Fake (URL `?source=`, sonst letzte Wahl, sonst Live), Hinweis mit Startbefehl, wenn simcore nicht erreichbar ist. Store gleicht nach jedem `hello` neu ab (Tabellen, Pedal) und holt bei abgelehntem `setTableCells` die Tabelle neu. Tune speichern/laden/zurücksetzen in der UI als JSON (`tuning-sim-tune` v1, Achsen werden geprüft), Laden ist ein Undo-Schritt; `saveTune`/`loadTune` im Protokoll entfallen dafür. Jeder Dyno-Lauf zeigt, welcher Tune ihn erzeugt hat. Gemessene Drehzahlen der Läufe werden für das Overlay interpoliert. Abnahme automatisiert: `npm run test:e2e` gegen echtes simcore (auch in CI), Zündung −5° → 304,1 → 296,4 Nm. 150 UI-Tests plus 2 End-to-End-Tests.

### Iteration 7 – Sound an simcore koppeln
- Akustik aus dem Spike als `acoustic/`-Modul in simcore, Parameter aus der Simulation (`AcousticParams`).
- Amplitude und Klangfarbe aus Last, Zündwinkel, Lambda; Drehzahlbegrenzer und Schubabschaltung hörbar.
- Lautstärke/Mute über UI.
**Abnahme:** Vollgas-Sweep tönt glaubwürdig; Spätzündung tönt hörbar matter; kein Knacksen bei Lastwechseln.
**Umgesetzt (2026-11-22):** ADR 0007. Akustik und DSP als Bibliothek `simcore_acoustic` (Spike nutzt sie mit). Simulation → `AcousticParams` (Füllung, Spätzündung gegen MBT, λ, Kraftstoffabschaltung) → Port `IAcousticSink` → Triple Buffer → miniaudio-Callback (`SoundRenderer`, `AudioOutput`). Spätzündung macht die Pulse weicher (10° spät: Spektralschwerpunkt −16 bis −20 %, Pegel ±3 dB). Mageres Gemisch klingt rauer. Zusätzlich nötig: **Schubabschaltung** in der ECU (Lab + C++, Golden unverändert) und Abgasgeometrie in der Motordatei. `setAudio` + `hello.audio`, Lautstärke/Mute in der UI (Taste M). `simcore --sound-sweep out.wav [--ignition-offset -10]` rendert einen Sweep offline, `--no-audio` für CI. Abnahme gemessen in `core/tests/sound_acceptance_test.cpp` (Klickfreiheit, Helligkeit, Pegel). 93 C++-, 64 Lab-, 154 UI-Tests. «Glaubwürdig» muss der Nutzer noch anhören.

### Iteration 7b – Pops & Bangs im Schub (vorgezogen aus Iteration 10, Wunsch des Nutzers)
- Schub-Einstellungen im Tune: Schubabschaltung ein/aus, Schub-Spätzündung, Schub-Anfettung.
- Nachverbrennung und Katalysatortemperatur (research.md §2.10a), zuerst Lab, dann C++.
- Knaller und Knistern im Sound, abhängig von Einspritzung im Schub, Spätzündung und Kat-Temperatur.
- UI-Panel «Overrun», Einstellungen in der Tune-Datei.
**Abnahme:** Serie still im Schub; Schubabschaltung aus → Blubbern; Pops-Tune knallt, warmer Kat knallt mehr; Remap hörbar.
**Umgesetzt (2026-11-22):** ADR 0008. Neues Golden File `i6_30_na_overrun.csv` (C++ bitgenau, Vollgas-Golden unverändert). `getOverrunSettings`/`setOverrunSettings`, `state.catalyst_C`/`overrunFueling`. `simcore --sound-blips out.wav [--no-overrun-cut --overrun-retard 35 --overrun-enrichment 0.1]`. Gemessen: Pops-Tune im Schub ~10 dB lauter als Serie mit einzelnen Bangs, zweiter Schub (heisserer Kat) lauter als der erste. 111 C++-, 71 Lab-, 160 UI-Tests.

### Iteration 7c – 2-Step im Stand (vorgezogen aus Iteration 10, Wunsch des Nutzers)
- Launch Control ohne Getriebe: zweiter, tiefer Drehzahlbegrenzer (z. B. 4000/min) bei Vollgas im Stand, mit Spätzündung und Zündunterbrechung (Technik aus 7b), Einstellungen im Tune.
- Zuerst Lab, Golden File, dann C++; Schalter und Einstellungen in der UI.
**Abnahme:** Vollgas mit aktivem 2-Step hält die Drehzahl am Launch-Limit und knallt hörbar; aus → normaler Begrenzer.
**Umgesetzt (2026-11-28):** ADR 0014. Zündunterbrechung mit weiter eingespritztem Kraftstoff im MVM (research.md §3.4), Launch-Einstellungen im Tune (ein/aus, Launch-Drehzahl, Spätzündung) und Launch-Taste als Live-Eingang. Neues Golden File `i6_30_na_launch.csv` (C++ bitgenau, die anderen Golden Files unverändert). Protokoll: `getLaunchSettings`/`setLaunchSettings`/`setLaunchSwitch`, `state.launchSwitch`/`launchActive`/`sparkCut`. UI-Panel «Launch control · 2-step», Taste L. Gemessen: Drehzahl bleibt bei 3900–4000/min, ~26 Wechsel pro Sekunde, Kat 430 → 635 °C in 3,5 s; `simcore --sound-launch out.wav` knallt mit Spitzen bis 0,41 (Serien-Begrenzer 0,17). 139 Lab-, 138 C++-, 221 UI-Tests, 4 End-to-End-Tests.

### Iteration 8 – Turbo, Klopfen, Turbo-Sound
- Verdichter-/Turbinenmodell, Wellendynamik, Wastegate (Open Loop + PID auf `boostTarget`), Ladeluftkühler, Abgasgegendruck.
- Klopfmodell (Livengood-Wu mit Douaud-Eyzat) und Klopfregelung (Zündrücknahme).
- BOV und Surge-Erkennung.
- Sound: Verdichterpfeifen, BOV-Abblasen, Verdichterpumpen ohne BOV, gedämpfter Auspuffklang hinter der Turbine.
- Presets `i6_30_turbo`, `i4_20_turbo`; Gauges Turbo-Drehzahl, Wastegate-Duty.
**Abnahme:** Turboloch sichtbar und hörbar; schlecht eingestellter PID schwingt; zu viel Frühzündung unter Boost führt zu Klopfen und Leistungsverlust.
**Umgesetzt (2026-12-24):** ADR 0016. Pumpen entsteht aus dem Greitzer-Modell, nicht aus einem Effekt. `i6_30_turbo` 440 Nm / 248 kW bei 175 kPa, `i4_20_turbo` 304 Nm / 164 kW bei 195 kPa. Turboloch: 1,76 s bis 90 % Ladedruck bei 2000/min, 0,42 s bei 4500/min. Falscher PID schwingt um 39 kPa; +3° Zündung klopft, die Klopfregelung fängt es ab. Neue Golden Files (zwei Sweeps, ein Ladedruck-Übergang), C++ bitgleich. Motorwechsel zur Laufzeit mit `loadEngine`; UI mit Motorauswahl, Panels «Boost» und «Fuel & knock». Livengood-Wu im 0D-Lab bestätigt die einfache Klopfgrenze. Hören: `simcore --engine i6_30_turbo --sound-boost out.wav`.

### Iteration 9 – Kompressor/Supercharger
- Verdrängerlader (Roots/Schraube) und Zentrifugalkompressor, Riemenübersetzung, Antriebsleistung, Bypass.
- Sound: Laderheulen proportional zur Laderdrehzahl.
- Preset `v8_62_supercharged`; Dyno-Vergleich Turbo vs. Kompressor.
**Abnahme:** Kompressor liefert Ladedruck ohne Verzögerung, kostet sichtbar Leistung, heult hörbar.
**Umgesetzt (2026-12-24):** ADR 0017. Presets `i6_30_roots` (387 Nm / 246 kW), `i6_30_centrifugal` (242 kW) und `v8_62_supercharged` (Schraube, 783 Nm / 486 kW, bis 39 kW am Riemen). Ladedruck beim Roots nach 0,13–0,38 s zu 95 % da (Turbo: bis 1,76 s für 90 %). Riemenscheibe einstellbar, UI-Panel «Supercharger» mit Ladedruck, Laderdrehzahl, Antriebsleistung und Bypass-Lampe. Vier neue Golden Files, C++ bitgleich. Vergleichsplot `lab/output/charger_comparison.png` (`python -m tuning_lab.report`). Hören: `simcore --engine v8_62_supercharged --sound-boost out.wav`.

### Iteration 10 – Antriebsstrang, Rollenprüfstand, Tuning-Funktionen
- Getriebe, Achse, Kupplung, Fahrzeugmodell, Rollenprüfstand-Modus, Schalten per Tastatur/UI.
- ECU: Launch Control, Flat Shift (Zündunterbrechung). (Pops & Bangs im Schub: erledigt in 7b, hier ggf. als Tabelle über der Drehzahl.)
- Sound: Drehzahlabfall beim Schalten, Fehlzündungen.
**Abnahme:** Durchzug im 4. Gang auf der Rolle; Launch und Flat Shift hörbar.
**Umgesetzt (2026-11-28):** ADR 0015, research.md §8.5. Lab `drivetrain.py`, `car.py`, `roller.py`; C++ `domain/drivetrain/` und `domain/dyno/roller` bitgenau (neue Golden Files `i6_30_na_roller.csv`, `i6_30_na_drive.csv`, alte unverändert). Kupplung als Zustandsautomat ohne Flattern, 6-Gang sequenziell mit automatischer Kupplung, Fahrzeug auf Rolle mit Fahrwiderstand, Abwürgen und Neustart, Launch über die Kupplung im Stand, Flat Shift im Tune (`launchSettings.flatShift`). Protokoll: `shift`, `setClutch`, `startRollerRun`, `dynoMode: roller`, `dynoResult.kind/gear`, `state.gear/clutch/vehicleSpeed_kmh/wheelTorque_Nm/clutchLocked/shifting`. UI: Panel «Gearbox · roller dyno» (E/Q schalten, C Kupplung), Rollenlauf im Dyno-Panel (Overlay mit dem Motorlauf), Flat-Shift-Schalter. Gemessen: 0–100 km/h 5,9 s, 4. Gang 175 kW Rad gegenüber 196 kW Motor, Schaltpause mit Flat Shift halb so laut wie das Hochdrehen ohne (`simcore --sound-drive`). 152 Lab-, 158 C++-, 234 UI-Tests, 5 End-to-End-Tests.

### Iteration 10b – Bremse (Wunsch des Nutzers)
**Umgesetzt (2026-11-28):** Bremspedal (Taste B, Knopf «Brake»): 0,9 g beim fahrenden Auto, hält das stehende Auto gegen den Motor (research.md §8.5), `setBrake {value}`, `state.brake`. Golden Files unverändert (ohne Bremse rechnet alles in derselben Reihenfolge). Dazu behoben: Gedrückte Leertaste scrollte die Seite, weil nur der erste Tastendruck `preventDefault` bekam. 155 Lab-, 162 C++-, 235 UI-Tests, 5 End-to-End-Tests.

### Iteration 11 – Zylinderaufgelöstes 0D-Modell (Sound v2)
- Pro Zylinder: Volumen über Kurbelwinkel, Wiebe-Brennverlauf, Druck/Temperatur, Ventilströmung, Auslassmassenstrom als Schallquelle.
- Optional 1D-Auspuff. Schritt ≤ 2° KW bei Drehzahlgrenze.
- Vergleich MVM vs. 0D (Drehmoment) im Lab.
**Abnahme:** Krümmerlänge verändert hörbar Klang und messbar die Drehmomentkurve.
**Teilweise umgesetzt (2026-11-28, Welle 1, ADR 0010):** Python-Prototyp `lab/src/tuning_lab/zero_d/` (RK4 über Kurbelwinkel, Wiebe, Woschni, Ventilströmung, Konstantdruck-Ränder), Vergleich mit dem MVM (`python -m tuning_lab.zero_d.report`): Volllast 276 Nm statt 304 Nm, ab 5000/min −20 %, weil ohne Gasdynamik keine Schwingrohraufladung. 58 neue Lab-Tests. Offen war danach die Gasdynamik.
**Fertig umgesetzt (2026-12-24):** ADR 0018, research.md §7.5 und §7.6a. Das 0D-Modell rechnet Druckwellen im Primärrohr und erzeugt je Motor die Tabellen `headerGain` und `exhaustPulses`; simcore nutzt sie live. Gemessen am `i6_30_na` mit 95 statt 55 cm: +16 Nm bei 5700/min, −6 Nm bei 3300–4100/min, einzelne Motorordnungen ändern sich um mehr als 6 dB. UI-Panel «Exhaust header» mit Länge und Schalter für die berechneten Pulse, beides in der Tune-Datei. Neues Golden File `i6_30_na_long_header_sweep.csv`, alte bitgleich. Hören: `simcore --sound-sweep out.wav --primary-length 0.95 --pulses gas-dynamics`.

### Iteration 12 – Tauri-Desktop-App
- Tauri v2, simcore als Sidecar (`bundle.externalBin`), sauberes Starten/Beenden.
**Abnahme:** installierbares Paket für mein OS.
**Weitgehend umgesetzt (2026-11-28, Welle 1, ADR 0009):** `app/` mit Tauri 2.12, simcore als Sidecar (Start, WebSocket-Handshake abwarten, SIGTERM beim Beenden, Parent-Death-Signal), RPM per `npm run build`. 21 Rust-Tests. Offen war danach CI, Port zur Laufzeit und das Schliessen des Fensters.
**Fertig umgesetzt (2026-12-24):** Nachtrag in ADR 0009. Freier Port, wenn 47800 belegt ist; Sidecar `tuning-sim-simcore`; CI-Job `app`; Schliessen am entpackten Paket geprüft. Die Installation mit `sudo dnf install` macht der Nutzer selbst.

### Iteration 13 – Extras
- 3D-Kennfeld (react-three-fiber), einfaches 3D-Auto, .msq-Import, weitere Presets.
**Teilweise umgesetzt (2026-11-28, Welle 1):** 3D-Kennfeld nur zur Anzeige (ADR 0013, `ui/src/ui/map3d/`) und .msq-Import im Tune-Menü (ADR 0012, `ui/src/domain/msq/`). 54 neue UI-Tests (214). Offen waren danach 3D-Auto und weitere Presets.
**Fertig umgesetzt (2026-12-25):** ADR 0019. 3D-Auto auf den Rollen (`ui/src/ui/car3d/`): Räder, Einfedern, Bremslicht, Flammen bei Zündunterbrechung. Vier Motoren: `i4_20_na` (191 Nm / 116 kW), `v8_50_crossplane_na` (483 Nm / 291 kW), `v8_50_flatplane_na` (483 Nm / 354 kW, bis 8200/min), `boxer4_20_turbo` (307 Nm / 169 kW), alle mit Golden File, C++ bitgleich. Klangtest: Crossplane-Bänke ungleichmässig, Flatplane gleichmässig; der Boxer rumpelt nur wegen der ungleichen Krümmer. Drehzahlmesser und Dyno folgen dem Begrenzer. Bearbeiten in 3D bewusst nicht umgesetzt.

### Iteration 14 – Kaltstart (aus dem Backlog)
- Motortemperatur, kalte Reibung, angehobener Leerlauf und Kat-Heizen; plausible Abgastemperatur im Leerlauf.
**Abnahme:** Nach dem Kaltstart hält der Motor eine erhöhte Drehzahl, bis der Kat warm ist, danach sinkt sie; Leerlauf-EGT 400–700 °C; C++ bitgleich.
**Umgesetzt (2026-12-25):** ADR 0020, research.md §2.10, §2.10b, §3.6. Referenzmotor: 1200/min für ~10 s, danach ~900/min, warm 765/min; EGT im Leerlauf 544 °C (vorher ~1000). Neues Golden File `i6_30_na_cold_start.csv`. Protokoll `startEngine`, UI-Panel «Cold start · warm-up», Hören mit `simcore --sound-cold-start out.wav`.

### Iteration 15 – Abgassystem (aus dem Backlog)
- Kat, Vorschalldämpfer und Endtopf wählbar, mit Wirkung auf Gegendruck und Klang.
**Abnahme:** Jede Kombination klingt hörbar anders, offen ist lauter als Serie, Kammertopf leiser; Leistung ändert sich plausibel; Serie bleibt bitgleich.
**Umgesetzt (2026-12-25):** ADR 0021, research.md §2.8a, §6.4a. Turbomotor offen: 250 → 253 kW und früherer Ladedruck; Sauger nur wenige kW. Pegel im Mittel: Kammertopf ca. −6 dB, Vorschalldämpfer −3 bis −4 dB, offen ca. +6 dB und über 10 % heller. Neues Golden File `i6_30_turbo_open_exhaust_sweep.csv`.

### Iteration 16 – Feinschliff (aus dem Backlog)
**Umgesetzt (2026-12-25):** Die Desktop-App startet simcore nach einem Absturz neu (ADR 0009, Nachtrag). Knaller beim Flat Shift sind deutlich hörbar (Spitze typisch ~0,55 statt ~0,1), weil dort die ganze Ladung unverbrannt in den Auspuff gelangt.

---

## 9. Risiken und Gegenmassnahmen

| Risiko | Gegenmassnahme |
|---|---|
| Sound enttäuscht | Früher Spike (Iteration 3); Referenz-WAVs; Ansatz in Iteration 11 vertiefen; optional `EngineSimSoundAdapter` hinter demselben Port (MIT, Lizenzhinweis) |
| Zu viele neue Technologien | Höchstens eine neue Disziplin pro Iteration |
| Audio knackt | Strikte Thread-Regeln, Parameter-Interpolation, Puffergrösse konfigurierbar |
| Physik unplausibel | Plausibilitätstests mit Grössenordnungen, Golden Files, Vergleich mit Seriendaten |
| Motivation sinkt | Jede Iteration liefert etwas Sicht- oder Hörbares |
| Lizenzprobleme | Nur MIT/BSD/Zlib/Public-Domain-Code übernehmen, GPL nur als Ideenquelle |

---

## 10. Backlog (Ideen ohne Termin)

- Software-in-the-Loop mit dem rusEFI-Simulator als echter ECU
- Ethanol/E85 mit eigenem Lambda-Stöchiometrie-Wert
- Nockenwellenverstellung (VANOS) als Tabelle
- Ansaugsound, Ventiltrieb- und Steuerkettengeräusche
- Logging und Log-Viewer (wie MegaLogViewer)
- Auto-Tune der VE-Tabelle aus simulierten Lambda-Messungen
- WebAssembly-Web-Demo
- simcore liefert den Basis-Tune (aus `shared/tables`) mit, damit «Original» in der UI nicht vom Stand beim Verbinden abhängt (ADR 0006)
- Audio-Ausgabegerät in der UI wählbar machen (simcore spielt auf dem System-Standardgerät, ADR 0007)
- Ansaug- und Mechanikgeräusch (research.md §6.5) sowie gemessene/entworfene Schalldämpfer-IR (§6.4)
- Erledigt in Welle 1 (2026-11-28): Origin-Check im WebSocket-Server (ADR 0011), Achsen auf 6 Dezimalen gerundet
- Achsen-Rundung nach Rolle statt nach Einheit (`table_units::axisFromSi`, Aufruf in `protocol.cpp`)
- 3D-Ansicht: gleiche Tabellenauswahl wie der Editor (Auswahl aus `TablePanel` heben), Bearbeiten in 3D, Panel nur auf Knopfdruck
- .msq: mit echter TunerStudio-Datei prüfen (Zeilenreihenfolge), stoich aus der Datei statt 14,7
- Tauri: AppImage, Lizenzliste per `cargo about`
- 0D: Woschni-Verbrennungsterm, Brenndauer-Tabelle; Schwingrohr auf der Ansaugseite
- Krümmerlänge: Wirkung auf die Ausschiebearbeit (heute nur auf die Luftmasse)
- Rollenlauf im 4. Gang dauert in Echtzeit ~37 s; optional ein Trägheits-Prüfstand ohne Fahrwiderstand (schneller) oder ein «Zeitraffer»
- Fake-Quelle: Antrieb nur angedeutet (kein Kupplungsschlupf, Rollenlauf = Motorkurve × η)
- Fahrzeugdaten in eine eigene Datei `shared/vehicles/` auslagern, wenn es mehrere Autos gibt

---

## 11. Nächste Welle (Iterationen 7c, 10, 8, 9)

**Stand 2026-11-28:** 7c fertig; Vorbereitung als Iteration 10a umgesetzt (Variante A + Stub-Felder, vom Nutzer dem Lead überlassen): Beispiele in `shared/protocol/v1/`, Vertragstests in core und ui, `state` mit `iat_C`, Turbo- und Antriebsfeldern als `null`. Der Typecheck fand dabei gleich eine Lücke (`iat_C` nur in der UI). Ursprünglicher Vorschlag:

**Reihenfolge (vom Nutzer freigegeben, 2026-11-28):** 7c 2-Step → 10 Antriebsstrang → 8 Turbo → 9 Kompressor.

**Problem:** Jede dieser Iterationen ändert dieselben Stellen: `StateSnapshot` und Befehle (`ports/messages.hpp`, `adapters/protocol.cpp`), die TS-Typen (`ui/src/protocol/messages.ts`, `parse.ts`), `docs/interface.md`, `engine_definition`, `ecu.cpp`, `simulation_service.cpp` und die Golden Files. Heute ist das Protokoll dreimal von Hand gepflegt.

**Vorschlag A – Vertragstest mit gemeinsamen Beispielen (empfohlen, keine neue Abhängigkeit):**
`shared/protocol/v1/examples/*.json` mit einem Beispiel je Nachricht (`state`, `hello`, `table`, alle Befehle). Ein C++-Test decodiert jedes Beispiel bzw. encodiert das passende Struct und vergleicht; ein Vitest-Test parst dieselben Dateien mit `parse.ts`. Ändert jemand eine Seite allein, wird ein Test rot. `interface.md` verweist auf die Beispiele.

**Vorschlag B – JSON Schema als Quelle:** `shared/protocol/v1/*.schema.json`, TS-Typen generiert (z. B. json-schema-to-typescript), C++ prüft gegen das Schema im Test. Stärker, aber Codegen und neue Werkzeuge. Erst sinnvoll, wenn A nicht reicht.

**Stub-Felder vorab vereinbaren:** In einer kleinen Vorbereitungs-Iteration kommen die neuen `state`-Felder als `null` bzw. Standardwert ins Protokoll (v1 erlaubt neue Felder): `boost_kPa`, `turboSpeed_rpm`, `wastegateDuty`, `knockRetard_deg`, `gear`, `clutch`, `vehicleSpeed_kmh`, `wheelTorque_Nm`, dazu leere Motordatei-Blöcke `boost` und `drivetrain`. Danach gehören 8 die Turbo-Felder und `domain/boost/`, 10 die Antriebs-Felder und `domain/drivetrain/`.

**Was dann parallel geht und was nicht:** Mit A und den Stubs könnten 8 und 10 in getrennten Branches laufen. Sequenziell bleiben: Änderungen an `ecu.cpp` und `simulation_service.cpp` (Merge-Konflikte erwartet, aber klein) und vor allem die **Golden Files**: Beide Iterationen ändern das Vollgas-Golden. Lab → Golden → C++ muss nach jedem Merge neu erzeugt und bitgenau geprüft werden. Empfehlung: 7c allein, dann Vorbereitung (A + Stubs), dann 10 und 8 parallel mit getrennten Golden Files (`*_drivetrain.csv`, `*_turbo.csv`) und einem gemeinsamen Abgleich des Vollgas-Goldens am Schluss.

