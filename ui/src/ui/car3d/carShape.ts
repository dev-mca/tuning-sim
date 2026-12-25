import { ExtrudeGeometry, Shape } from 'three';

/** Dimensions of a generic coupé in metres; x points forward, y up, the origin is on the floor. */
export const CAR = {
  frontAxleX: 1.42,
  rearAxleX: -1.38,
  trackHalf: 0.78,
  wheelRadius: 0.33,
  wheelWidth: 0.24,
  bodyWidth: 1.62,
  cabinWidth: 1.34,
  tailX: -2.2,
  noseX: 2.3,
} as const;

const ARCH_RADIUS = 0.4;
const SILL_Y = 0.2;
const BEVEL = { bevelEnabled: true, bevelThickness: 0.08, bevelSize: 0.06, bevelSegments: 4 };

/** Side view of the lower body with both wheel arches, extruded across the car. */
export function bodyGeometry(): ExtrudeGeometry {
  const { frontAxleX, rearAxleX, wheelRadius, tailX, noseX, bodyWidth } = CAR;
  // Half width of the arch opening at the height of the sill.
  const arch = Math.sqrt(ARCH_RADIUS ** 2 - (wheelRadius - SILL_Y) ** 2);
  const startAngle = Math.PI + Math.asin((wheelRadius - SILL_Y) / ARCH_RADIUS);
  const endAngle = -Math.asin((wheelRadius - SILL_Y) / ARCH_RADIUS);
  const shape = new Shape();
  shape.moveTo(tailX + 0.08, SILL_Y + 0.1);
  shape.lineTo(rearAxleX - arch, SILL_Y);
  shape.absarc(rearAxleX, wheelRadius, ARCH_RADIUS, startAngle, endAngle, true);
  shape.lineTo(frontAxleX - arch, SILL_Y);
  shape.absarc(frontAxleX, wheelRadius, ARCH_RADIUS, startAngle, endAngle, true);
  shape.lineTo(noseX - 0.08, SILL_Y);
  shape.quadraticCurveTo(noseX + 0.04, 0.45, noseX - 0.12, 0.66);
  shape.quadraticCurveTo(1.7, 0.86, 0.95, 0.9); // bonnet
  shape.lineTo(-1.5, 0.95);
  shape.quadraticCurveTo(-2.0, 0.98, tailX, 0.92); // boot lid
  shape.quadraticCurveTo(tailX - 0.06, 0.6, tailX + 0.08, SILL_Y + 0.1);
  return extrudeAcross(shape, bodyWidth);
}

/** Cabin with a fast roof line; drawn as dark glass. */
export function cabinGeometry(): ExtrudeGeometry {
  const shape = new Shape();
  shape.moveTo(1.05, 0.88);
  shape.quadraticCurveTo(0.45, 1.27, 0.05, 1.31); // windscreen
  shape.quadraticCurveTo(-0.6, 1.36, -1.15, 1.18); // roof
  shape.quadraticCurveTo(-1.5, 1.05, -1.75, 0.93); // rear window
  shape.lineTo(1.05, 0.88);
  return extrudeAcross(shape, CAR.cabinWidth);
}

function extrudeAcross(shape: Shape, width: number): ExtrudeGeometry {
  const depth = width - 2 * BEVEL.bevelThickness;
  const geometry = new ExtrudeGeometry(shape, { depth, curveSegments: 24, ...BEVEL });
  geometry.translate(0, 0, -depth / 2);
  return geometry;
}
