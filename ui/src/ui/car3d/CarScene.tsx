import { Canvas, useFrame } from '@react-three/fiber';
import { type ReactNode, type RefObject, useEffect, useMemo, useRef } from 'react';
import type { Group, MeshStandardMaterial } from 'three';

import { bodyPitch_rad, flamesVisible, shownWheelSpeed_rad_s } from '../../domain/carMotion.ts';
import { clampFrameDt, smoothTowards } from '../../domain/smoothing.ts';
import type { SimStore } from '../../state/simStore.ts';
import { useStore } from '../../state/StoreContext.ts';
import { SURFACE } from '../theme/palette.ts';
import { OrbitRig } from '../three/OrbitRig.tsx';
import { bodyGeometry, cabinGeometry, CAR } from './carShape.ts';

const PAINT = '#1f5fbf';
const GLASS = '#0d1218';
const RUBBER = '#16181b';
const RIM = '#b9bec6';
const METAL = '#4a5059';
const TAIL_LIGHT = '#ff2a1a';
const FLAME = '#ffa640';
const SPOKES = 5;
const ROLLER_RADIUS = 0.16;
/** Two rollers cradle each rear wheel; their centres sit this far before and behind the axle. */
const ROLLER_OFFSET = 0.3;
const ROLLER_Y =
  CAR.wheelRadius - Math.sqrt((CAR.wheelRadius + ROLLER_RADIUS) ** 2 - ROLLER_OFFSET ** 2);
const PITCH_TIME_CONSTANT_S = 0.12;
const TAIL_LIGHT_IDLE = 0.35;
const TAIL_LIGHT_BRAKE = 3;
const FLAME_MIN_LENGTH = 0.35;
const ACROSS: [number, number, number] = [Math.PI / 2, 0, 0]; // cylinder axis along z

/** The car on the roller dyno. Everything that moves is changed per frame, outside React. */
export function CarScene({ active }: { active: boolean }) {
  const store = useStore(); // passed on as a prop, like in SurfaceScene
  return (
    <Canvas
      frameloop={active ? 'always' : 'never'}
      dpr={[1, 2]}
      camera={{ position: [-4.6, 2.1, 4.4], fov: 32 }}
      aria-label="3D view of the car on the roller dyno"
    >
      <color attach="background" args={[SURFACE.panel]} />
      <hemisphereLight args={['#dfe8f5', '#20242b', 1.6]} />
      <directionalLight position={[-3, 6, 4]} intensity={2.4} />
      <directionalLight position={[4, 3, -4]} intensity={1} />
      <Floor />
      <Car store={store} />
      <OrbitRig targetHeight={0.55} minDistance={3.5} maxDistance={12} />
    </Canvas>
  );
}

function Floor() {
  return (
    <mesh rotation={[-Math.PI / 2, 0, 0]} position={[0, -0.005, 0]}>
      <circleGeometry args={[3.4, 64]} />
      <meshStandardMaterial color={SURFACE.raised} roughness={0.95} />
    </mesh>
  );
}

function Car({ store }: { store: SimStore }) {
  const body = useRef<Group>(null);
  const rearAxle = useRef<Group>(null);
  const frontRollers = useRef<Group>(null);
  const backRollers = useRef<Group>(null);
  const flames = useRef<Group>(null);
  const tailLights = useRef<MeshStandardMaterial>(null);
  const shapes = useMemo(() => ({ body: bodyGeometry(), cabin: cabinGeometry() }), []);
  useEffect(
    () => () => {
      shapes.body.dispose();
      shapes.cabin.dispose();
    },
    [shapes],
  );

  useFrame((_, delta) => {
    const state = store.latestState();
    if (state === null) {
      return;
    }
    const dt_s = clampFrameDt(delta);
    const speed_kmh = state.vehicleSpeed_kmh ?? 0;
    const brake = state.brake ?? 0;
    const wheelStep_rad = shownWheelSpeed_rad_s(speed_kmh, CAR.wheelRadius) * dt_s;
    turn(rearAxle, -wheelStep_rad); // x points forward: rolling forward is negative around z
    for (const rollers of [frontRollers, backRollers]) {
      turn(rollers, (wheelStep_rad * CAR.wheelRadius) / ROLLER_RADIUS);
    }
    if (body.current !== null) {
      const pitch = bodyPitch_rad(state.wheelTorque_Nm ?? 0, brake, speed_kmh);
      body.current.rotation.z = smoothTowards(
        body.current.rotation.z,
        pitch,
        dt_s,
        PITCH_TIME_CONSTANT_S,
      );
    }
    if (tailLights.current !== null) {
      tailLights.current.emissiveIntensity = brake > 0 ? TAIL_LIGHT_BRAKE : TAIL_LIGHT_IDLE;
    }
    if (flames.current !== null) {
      flames.current.visible = flamesVisible(state);
      flames.current.scale.x = FLAME_MIN_LENGTH + Math.random();
    }
  });

  return (
    <>
      <group ref={body}>
        <mesh geometry={shapes.body}>
          <meshStandardMaterial color={PAINT} metalness={0.55} roughness={0.32} />
        </mesh>
        <mesh geometry={shapes.cabin}>
          <meshStandardMaterial color={GLASS} metalness={0.4} roughness={0.15} />
        </mesh>
        <BothSides z={0.55}>
          <mesh position={[CAR.tailX - 0.07, 0.76, 0]}>
            <boxGeometry args={[0.05, 0.09, 0.42]} />
            <meshStandardMaterial color={SURFACE.canvas} />
          </mesh>
          <mesh position={[CAR.noseX - 0.1, 0.6, 0]}>
            <boxGeometry args={[0.14, 0.08, 0.36]} />
            <meshStandardMaterial color="#ffffff" emissive="#dfe9ff" emissiveIntensity={1.2} />
          </mesh>
          <mesh position={[CAR.tailX, 0.3, -0.05]} rotation={[0, 0, Math.PI / 2]}>
            <cylinderGeometry args={[0.055, 0.055, 0.3, 20]} />
            <meshStandardMaterial color={RIM} metalness={0.9} roughness={0.25} />
          </mesh>
        </BothSides>
        <mesh position={[CAR.tailX - 0.1, 0.76, 0]}>
          <boxGeometry args={[0.03, 0.05, 1.42]} />
          <meshStandardMaterial
            ref={tailLights}
            color={TAIL_LIGHT}
            emissive={TAIL_LIGHT}
            emissiveIntensity={TAIL_LIGHT_IDLE}
          />
        </mesh>
        <group ref={flames} position={[CAR.tailX - 0.15, 0.3, 0]} visible={false}>
          <BothSides z={0.5}>
            {/* The cone points backwards with its base at the tailpipe. */}
            <mesh position={[-0.2, 0, 0]} rotation={[0, 0, Math.PI / 2]}>
              <coneGeometry args={[0.06, 0.4, 16]} />
              <meshBasicMaterial color={FLAME} transparent opacity={0.85} />
            </mesh>
          </BothSides>
        </group>
      </group>
      <group position={[CAR.frontAxleX, CAR.wheelRadius, 0]}>
        <Wheels />
      </group>
      <group ref={rearAxle} position={[CAR.rearAxleX, CAR.wheelRadius, 0]}>
        <Wheels />
      </group>
      <group ref={frontRollers} position={[CAR.rearAxleX + ROLLER_OFFSET, ROLLER_Y, 0]}>
        <Roller />
      </group>
      <group ref={backRollers} position={[CAR.rearAxleX - ROLLER_OFFSET, ROLLER_Y, 0]}>
        <Roller />
      </group>
    </>
  );
}

function turn(group: RefObject<Group | null>, angle_rad: number): void {
  if (group.current !== null) {
    group.current.rotation.z += angle_rad;
  }
}

function BothSides({ z, children }: { z: number; children: ReactNode }) {
  return (
    <>
      <group position={[0, 0, z]}>{children}</group>
      <group position={[0, 0, -z]} scale={[1, 1, -1]}>
        {children}
      </group>
    </>
  );
}

/** Both wheels of one axle, turning around z. The spokes make the rotation visible. */
function Wheels() {
  return (
    <BothSides z={CAR.trackHalf - CAR.wheelWidth / 2 + 0.06}>
      <mesh rotation={ACROSS}>
        <cylinderGeometry args={[CAR.wheelRadius, CAR.wheelRadius, CAR.wheelWidth, 40]} />
        <meshStandardMaterial color={RUBBER} roughness={0.9} />
      </mesh>
      <mesh rotation={ACROSS} position={[0, 0, 0.005]}>
        <cylinderGeometry args={[0.235, 0.235, CAR.wheelWidth, 40]} />
        <meshStandardMaterial color={METAL} metalness={0.6} roughness={0.5} />
      </mesh>
      {Array.from({ length: SPOKES }, (_, spoke) => (
        <group key={spoke} rotation={[0, 0, (spoke * 2 * Math.PI) / SPOKES]}>
          <mesh position={[0.115, 0, CAR.wheelWidth / 2 + 0.01]}>
            <boxGeometry args={[0.23, 0.05, 0.025]} />
            <meshStandardMaterial color={RIM} metalness={0.8} roughness={0.3} />
          </mesh>
        </group>
      ))}
    </BothSides>
  );
}

/** One roller across the car, with a stripe so that its rotation is visible. */
function Roller() {
  return (
    <>
      <mesh rotation={ACROSS}>
        <cylinderGeometry args={[ROLLER_RADIUS, ROLLER_RADIUS, 2.1, 32]} />
        <meshStandardMaterial color={METAL} metalness={0.7} roughness={0.45} />
      </mesh>
      <mesh position={[ROLLER_RADIUS, 0, 0]}>
        <boxGeometry args={[0.012, 0.03, 2.1]} />
        <meshStandardMaterial color={SURFACE.accent} />
      </mesh>
    </>
  );
}
