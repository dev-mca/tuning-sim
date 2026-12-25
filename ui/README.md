# tuning-sim UI

Cockpit UI for tuning-sim: TypeScript (strict), React, Vite, Tailwind CSS v4.
Talks to `simcore` via WebSocket on `127.0.0.1` (from iteration 6; see `../docs/plan.md`).

```bash
cd ui
npm ci               # install exact versions from package-lock.json
npm run dev          # dev server with hot reload, http://localhost:5173
npm run build        # type check + production build into dist/
npm test             # Vitest unit tests (npm run test:watch while developing)
npm run test:e2e     # end-to-end test, needs a running simcore (see below)
npm run lint         # ESLint (type-aware rules)
npm run format       # Prettier (write); format:check only checks
```

## Live or fake

The cockpit starts with the source chosen last (switch in the bottom bar), `?source=fake` or
`?source=live` in the URL overrides it. Live mode connects to `ws://127.0.0.1:47800`; another
address goes into `ui/.env.local` as `VITE_SIMCORE_URL=ws://127.0.0.1:47801`.

```bash
./build/debug/core/simcore        # from the repository root, in a second terminal
cd ui && npm run test:e2e         # retard ignition by 5 deg (torque drops), 2-step holds 4000
```

Tunes are saved and loaded with the buttons at the top right (JSON, ADR 0006); they include
the overrun settings of the "Overrun · pops & bangs" panel (ADR 0008) and the launch settings
of the "Launch control · 2-step" panel (ADR 0014). Hold `L` (or the Launch button) with full
throttle for the 2-step; release to launch. The 'Gearbox · roller dyno' panel shifts with
`E`/`Q` and presses the clutch with `C` and the brake with `B` (ADR 0015); 1st gear, hold `C`, floor it, release `C`
launches the car. 'Roller run' in the dyno panel measures power at the wheels.
The engine list at the top loads another engine; turbo engines add the 'Boost' panel (ADR 0016),
supercharged ones the 'Supercharger' panel with the pulley slider (ADR 0017). The
'Exhaust header' panel sets the primary length and the pulse model of the sound (ADR 0018).
'Exhaust system' fits catalysts, silencers and headers (ADR 0021).
'Cold start' restarts the engine at 25 °C with a raised idle (ADR 0020).
The 'Car' panel shows the car on the rollers in 3D: wheels, squat, brake lights, flames (ADR 0019).

## Structure (iterations 5 and 6, ADR 0005/0006)

| Folder          | Content                                                                                   |
| --------------- | ----------------------------------------------------------------------------------------- |
| `src/protocol/` | Types of protocol v1 (`docs/interface.md`)                                                |
| `src/sim/`      | Port `SimSource`; `fake/` = fake simcore (engine, dyno, protocol) built on `shared/` data |
| `src/domain/`   | Pure logic: table interpolation, selection, edits, undo, smoothing, units                 |
| `src/state/`    | `SimStore` (snapshot for React, 60 Hz state outside React), dyno runs                     |
| `src/ui/`       | Components: gauges (SVG), table editor (canvas), dyno (uPlot), controls, theme            |

Table editor keys: arrows (Shift = extend), `+`/`-`, PageUp/PageDown (5 steps), `S` smooth,
`I` interpolate corners, Ctrl+Z / Ctrl+Y, Ctrl+A. Hold Space anywhere for full throttle.
