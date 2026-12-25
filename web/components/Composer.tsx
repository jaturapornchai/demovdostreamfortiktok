import { useEffect, useRef, useState, type FormEvent } from 'react';
import { Icon } from './Icon';

const LONGEST = 200; // kLongestTyped ใน live_show.cpp

type Props = { active: boolean; onBasket: () => void; onSend: (text: string) => Promise<boolean>; onHeart: () => void };

export function Composer({ active, onBasket, onSend, onHeart }: Props) {
  const field = useRef<HTMLInputElement>(null);
  const [typed, setTyped] = useState('');
  const text = typed.trim();

  // เข้าดูไลฟ์แล้วพิมพ์ถามได้ทันที ยกเว้นจอสัมผัสที่แป้นพิมพ์จะเด้งขึ้นมาบังภาพ
  useEffect(() => {
    if (active && matchMedia('(pointer: fine)').matches) field.current?.focus();
  }, [active]);

  async function submit(event: FormEvent) {
    event.preventDefault();
    if (!text) return;
    setTyped('');
    if (!(await onSend(text))) setTyped((now) => now || text);
  }

  return (
    <form className="composer" onSubmit={submit} inert={!active}>
      <button type="button" className="round cart" aria-label="สินค้าในไลฟ์" onClick={onBasket}>
        <Icon name="cart" />
      </button>
      <input ref={field} value={typed} maxLength={LONGEST} placeholder="พิมพ์ข้อความ…" aria-label="พิมพ์ข้อความ" autoComplete="off" onChange={(event) => setTyped(event.target.value)} />
      <button className={text ? 'round send ready' : 'round send'} aria-label="ส่งข้อความ">
        <Icon name="send" />
      </button>
      <button type="button" className="round heart" aria-label="ส่งหัวใจ" onClick={onHeart}>
        <Icon name="heart" />
      </button>
    </form>
  );
}
