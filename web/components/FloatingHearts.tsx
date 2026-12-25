import type { CSSProperties } from 'react';
import { Icon } from './Icon';

const COLORS = ['#ff2c55', '#ff739e', '#ffb840', '#ba73ff', '#59bfff'];
const between = (low: number, high: number) => low + Math.random() * (high - low);

export type Heart = { id: number; style: CSSProperties };

let last = 0;
export const newHeart = (): Heart => ({
  id: ++last,
  style: { '--drift': between(-60, 10), '--swing': between(-1, 1), '--size': between(46, 78), color: COLORS[Math.floor(Math.random() * COLORS.length)] } as CSSProperties,
});

// หัวใจที่ลอยขึ้นจากปุ่ม
export function FloatingHearts({ hearts, onDone }: { hearts: Heart[]; onDone: (id: number) => void }) {
  return hearts.map((heart) => (
    <span key={heart.id} className="floating" style={heart.style} onAnimationEnd={(event) => event.animationName === 'rise' && onDone(heart.id)}>
      <Icon name="heart" />
    </span>
  ));
}
