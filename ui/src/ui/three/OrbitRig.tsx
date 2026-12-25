import { useFrame, useThree } from '@react-three/fiber';
import { useEffect, useRef } from 'react';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';

interface OrbitRigProps {
  /** The camera circles around a point this far above the floor. */
  targetHeight: number;
  minDistance: number;
  maxDistance: number;
}

/** Mouse orbit (left drag), zoom (wheel) and pan (right drag) with three's OrbitControls. */
export function OrbitRig({ targetHeight, minDistance, maxDistance }: OrbitRigProps) {
  const camera = useThree((three) => three.camera);
  const element = useThree((three) => three.gl.domElement);
  const controls = useRef<OrbitControls | null>(null);

  useEffect(() => {
    const orbit = new OrbitControls(camera, element);
    orbit.target.set(0, targetHeight, 0);
    orbit.enableDamping = true;
    orbit.minDistance = minDistance;
    orbit.maxDistance = maxDistance;
    // Never look from below the floor.
    orbit.maxPolarAngle = Math.PI / 2;
    orbit.update();
    controls.current = orbit;
    return () => {
      orbit.dispose();
      controls.current = null;
    };
  }, [camera, element, targetHeight, minDistance, maxDistance]);

  // Damping needs an update every frame to glide out after the mouse is released.
  useFrame(() => {
    controls.current?.update();
  });
  return null;
}
