import { useSnapshot, useStore } from '../../state/StoreContext.ts';

/** Chooses the engine simcore runs; hidden while there is nothing to choose from. */
export function EngineSelect() {
  const store = useStore();
  const { hello, sweep, engineLoading } = useSnapshot();
  const engines = hello?.engines ?? [];
  if (hello === null || engines.length < 2) {
    return null;
  }
  return (
    <label className="flex items-center gap-2 text-xs text-muted">
      Engine
      <select
        value={engineLoading ?? hello.engine.id}
        disabled={sweep.active || engineLoading !== null}
        title="Loads another engine with its stock tune; dyno runs stay for comparison"
        onChange={(event) => {
          store.loadEngine(event.target.value);
          // Otherwise the space bar (throttle) would open the list again.
          event.target.blur();
        }}
        className="h-8 rounded-md border border-line bg-canvas px-2 text-sm text-ink focus:border-accent focus:outline-none disabled:opacity-40"
      >
        {engines.map((engine) => (
          <option key={engine.id} value={engine.id}>
            {engine.name}
          </option>
        ))}
      </select>
    </label>
  );
}
