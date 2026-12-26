import type { CSSProperties } from 'react';
import type { Game } from '@/lib/feed';

// เกมที่พิธีกรกำลังถาม แถบสีคือสัดส่วนคนที่ตอบข้อนั้น
export function GameCard({ game, onPick }: { game: Game; onPick?: (choice: number) => void }) {
  const votes = game.counts.reduce((sum, count) => sum + count, 0);
  const most = Math.max(...game.counts);
  const wins = (index: number) => game.revealed && (game.guess ? game.right === index + 1 : votes > 0 && game.counts[index] === most);
  return (
    <section className="game" aria-label="เกมในไลฟ์">
      <h2>{game.question}</h2>
      {game.choices.map((choice, index) => (
        <button
          key={choice}
          className={wins(index) ? 'choice win' : game.revealed ? 'choice lose' : 'choice'}
          style={{ '--share': votes ? game.counts[index] / votes : 0 } as CSSProperties}
          disabled={!onPick || game.revealed}
          onClick={() => onPick?.(index + 1)}
        >
          <b>{index + 1}</b>
          <span>{choice}</span>
          <em>{game.counts[index]}</em>
        </button>
      ))}
      <p>{game.revealed ? (game.guess ? 'เฉลยแล้ว' : 'ผลโหวต') : 'แตะข้อที่เลือก หรือพิมพ์เลขข้อในแชท'}</p>
    </section>
  );
}
