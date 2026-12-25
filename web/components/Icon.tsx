import { useSyncExternalStore } from 'react';

// ไอคอนจากฟอนต์ที่มากับ Windows เครื่องอื่นไม่มีฟอนต์นี้จึงใช้ตัวอักษรที่ทุกเครื่องมี
const GLYPHS = {
  heart: ['\uEB52', '\u2665\uFE0E'],
  cart: ['\uE7BF', '\u{1F6D2}'],
  send: ['\uE724', '\u27A4'],
  close: ['\uE711', '\u2715'],
  people: ['\uE716', '\u{1F465}'],
};

const never = () => () => {};
const onWindows = () => navigator.userAgent.includes('Windows');

export function Icon({ name }: { name: keyof typeof GLYPHS }) {
  const windows = useSyncExternalStore(never, onWindows, () => true);
  return (
    <span className="icon" aria-hidden>
      {GLYPHS[name][windows ? 0 : 1]}
    </span>
  );
}
