import { useEffect, useState, type FormEvent } from 'react';

const LONGEST = 20; // kLongestName ใน live_show.cpp
const KEPT = 'live-name';

// หน้าก่อนเข้าไลฟ์ เบราว์เซอร์ยอมให้มีเสียงหลังจากกดเท่านั้น named คือให้ใส่ชื่อที่พิธีกรจะเรียก
export function Entrance({ named, onEnter }: { named: boolean; onEnter: (name: string) => void }) {
  const [name, setName] = useState('');
  useEffect(() => setName(localStorage.getItem(KEPT) ?? ''), []);

  function submit(event: FormEvent) {
    event.preventDefault();
    if (named) localStorage.setItem(KEPT, name.trim());
    onEnter(named ? name.trim() : '');
  }

  return (
    <form className="cover" onSubmit={submit}>
      {named && (
        <input value={name} maxLength={LONGEST} placeholder="ชื่อที่ให้พิธีกรเรียก" aria-label="ชื่อที่ให้พิธีกรเรียก" autoComplete="nickname" onChange={(event) => setName(event.target.value)} />
      )}
      <button className="go">เข้าดูไลฟ์</button>
      <span>มีเสียง</span>
    </form>
  );
}
