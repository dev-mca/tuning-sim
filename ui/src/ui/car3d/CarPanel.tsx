import { lazy, Suspense, useEffect, useRef, useState } from 'react';

import { Panel } from '../layout/Panel.tsx';
import { SceneErrorBoundary } from '../map3d/SceneErrorBoundary.tsx';

/** Own chunk with three.js, like the 3D map (ADR 0013). */
const CarScene = lazy(() =>
  import('./CarScene.tsx').then((module) => ({ default: module.CarScene })),
);

/** The car on the roller dyno: wheels, squat, brake lights and exhaust flames follow the state. */
export function CarPanel() {
  const container = useRef<HTMLDivElement>(null);
  const [visible, setVisible] = useState(false);

  // The scene draws only while it is on screen; off screen it costs no GPU time.
  useEffect(() => {
    const element = container.current;
    if (element === null) {
      return;
    }
    const observer = new IntersectionObserver(([entry]) => {
      setVisible(entry?.isIntersecting ?? false);
    });
    observer.observe(element);
    return () => {
      observer.disconnect();
    };
  }, []);

  return (
    <Panel title="Car" subtitle="On the rollers · drag to orbit, wheel to zoom">
      <div ref={container} className="h-[22rem] w-full overflow-hidden rounded-md">
        <SceneErrorBoundary>
          <Suspense fallback={<p className="py-20 text-center text-sm text-muted">Loading 3D…</p>}>
            <CarScene active={visible} />
          </Suspense>
        </SceneErrorBoundary>
      </div>
    </Panel>
  );
}
