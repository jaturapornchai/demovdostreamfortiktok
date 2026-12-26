import type { Chat } from '@/lib/feed';

const COLORS = ['#5c8cdb', '#e0788c', '#66ad87', '#d99952', '#997acc', '#59a8b8'];

function colorOf(name: string): string {
  let sum = 0;
  for (const letter of name) sum = (sum * 31 + letter.codePointAt(0)!) >>> 0;
  return COLORS[sum % COLORS.length];
}

// ตัวอักษรในวงกลมหน้าชื่อ ข้ามสระที่เขียนหน้าพยัญชนะ
const initial = (name: string) => [...name.replace(/^[เแโใไ]+/, '')][0] ?? '';

// low คือเตี้ยลงเพื่อเว้นที่ให้เกม
export function Chats({ chats, answering, low }: { chats: Chat[]; answering: number; low: boolean }) {
  return (
    <ol className={low ? 'chats low' : 'chats'} aria-label="แชท" aria-live="polite">
      {chats.map((chat) => (
        <li key={chat.id} className={chat.id === answering ? 'answering' : undefined}>
          <span className="face" style={{ background: colorOf(chat.name) }} aria-hidden>
            {initial(chat.name)}
          </span>
          <div>
            <b className={chat.mine ? 'mine' : undefined}>{chat.name}</b>
            <p>{chat.text}</p>
          </div>
        </li>
      ))}
    </ol>
  );
}
