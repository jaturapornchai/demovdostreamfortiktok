'use client';

import { useCallback, useEffect, useRef, useState } from 'react';
import { type News, type Shop, Kind, loadShop, openStream, order, say } from '@/lib/feed';
import { Player } from '@/lib/player';
import { Chats } from './Chats';
import { Composer } from './Composer';
import { Entrance } from './Entrance';
import { FloatingHearts, type Heart, newHeart } from './FloatingHearts';
import { GameCard } from './GameCard';
import { Basket, ProductCard } from './Products';
import { TopBar } from './TopBar';

const QUIET: News = { ready: false, notice: 'กำลังต่อไลฟ์…', watching: 1, hearts: 0, goal: 0, crowd: true, product: 1, answering: 0, caption: '', game: null, note: null, chats: [] };
const TOAST = 2500; // มิลลิวินาที
const HEARTS_SHOWN = 24;
const AWAY = 60_000; // มิลลิวินาที ซ่อนหน้านี้นานกว่านี้คือไม่ได้ดูแล้ว วางสายให้พิธีกรได้พัก
const GATHER = 1200; // มิลลิวินาที รวมหัวใจที่กดรัวๆ เป็นการส่งครั้งเดียว
const DELAY = { here: 0.1, away: 0.5 }; // วินาที อินเทอร์เน็ตส่งช้าเร็วไม่เท่ากัน จึงเผื่อไว้มากกว่า

export function Live() {
  const canvas = useRef<HTMLCanvasElement>(null);
  const player = useRef<Player | null>(null);
  const leave = useRef<(() => void) | null>(null);
  const inside = useRef(false); // กดเข้าดูแล้ว
  const [owner, setOwner] = useState(true); // เปิดจากเครื่องที่รันไลฟ์ โปรแกรมเป็นผู้บังคับสิทธิ์จริง
  const [name, setName] = useState('');
  const [shop, setShop] = useState<Shop | null>(null);
  const [news, setNews] = useState(QUIET);
  const [ended, setEnded] = useState('');
  const [entered, setEntered] = useState(false);
  const [following, setFollowing] = useState(false);
  const [captions, setCaptions] = useState(false);
  const [basket, setBasket] = useState(false);
  const [picked, setPicked] = useState({ product: 0, during: 0 }); // เลือกเองจากตะกร้า จนกว่าพิธีกรจะพูดถึงชิ้นอื่น
  const [toast, setToast] = useState('');
  const [hearts, setHearts] = useState<Heart[]>([]);
  const [given, setGiven] = useState(0); // กดแล้วแต่ยังไม่ได้ส่ง

  const float = useCallback((count: number) => {
    setHearts((old) => [...old, ...Array.from({ length: count }, newHeart)].slice(-HEARTS_SHOWN));
  }, []);

  useEffect(() => {
    const here = location.hostname === 'localhost';
    setOwner(here);
    if (!Player.supported()) return setEnded('เบราว์เซอร์นี้เล่นไลฟ์ไม่ได้ ลองใช้ Chrome, Edge หรือ Safari รุ่นใหม่');
    let line: AbortController;
    let hidden: ReturnType<typeof setTimeout> | undefined;
    const playing = new Player(canvas.current!, here ? DELAY.here : DELAY.away);
    player.current = playing;
    const join = () => {
      const { signal } = (line = new AbortController());
      const back = () => void (inside.current && order('enter').catch(() => {}));
      watch(playing, signal, setShop, setNews, back)
        .then(() => signal.aborted || setEnded('ไลฟ์จบแล้ว'))
        .catch((error: Error) => signal.aborted || setEnded(error instanceof TypeError ? 'ไลฟ์จบแล้ว' : error.message));
    };
    const turn = () => {
      clearTimeout(hidden);
      if (document.hidden) hidden = setTimeout(() => line.abort(), AWAY);
      else if (line.signal.aborted) join();
    };
    leave.current = () => {
      document.removeEventListener('visibilitychange', turn);
      clearTimeout(hidden);
      line.abort();
      playing.close();
    };
    join();
    turn();
    document.addEventListener('visibilitychange', turn);
    return leave.current;
  }, []);

  const crowdHearts = useRef(-1);
  const sent = useRef(0);
  useEffect(() => {
    if (news === QUIET) return;
    const mine = Math.min(sent.current, Math.max(0, news.hearts - crowdHearts.current)); // ของเราลอยไปแล้วตอนกด
    if (crowdHearts.current >= 0 && news.hearts > crowdHearts.current + mine) float(news.hearts - crowdHearts.current - mine);
    if (crowdHearts.current >= 0) sent.current -= mine;
    crowdHearts.current = news.hearts;
  }, [news, float]);

  useEffect(() => {
    if (!toast) return;
    const timer = setTimeout(() => setToast(''), TOAST);
    return () => clearTimeout(timer);
  }, [toast]);

  const send = useCallback(async (sending: Promise<void>) => {
    try {
      await sending;
      return true;
    } catch (error) {
      setToast(error instanceof TypeError ? 'ส่งไม่ได้ ลองอีกครั้ง' : (error as Error).message);
      return false;
    }
  }, []);

  useEffect(() => {
    if (!given) return;
    const timer = setTimeout(() => {
      sent.current += given;
      setGiven(0);
      order('heart', String(given)).catch(() => (sent.current = 0)); // หัวใจหายไปบ้างไม่ต้องกวนคนดู
    }, GATHER);
    return () => clearTimeout(timer);
  }, [given]);

  async function enter(as: string) {
    setName(as);
    await player.current?.unmute();
    if (!(await send(order('enter')))) return;
    inside.current = true;
    setEntered(true);
  }

  // เจ้าของปิดไลฟ์ให้ทุกคน คนดูทั่วไปออกเฉพาะตัวเอง
  function close() {
    if (owner) return void send(order('close'));
    leave.current?.();
    setEnded('ออกจากไลฟ์แล้ว');
  }

  const buy = () => setToast('โหมดทดลอง ยังสั่งซื้อจริงไม่ได้');
  const number = picked.during === news.product && picked.product > 0 ? picked.product : news.product;
  const product = shop?.products[number - 1];
  const notice = toast || news.notice;

  return (
    <main className="stage">
      <canvas ref={canvas} className="host" width={1080} height={1920} role="img" aria-label="ภาพพิธีกร" />
      <div className="shade" />
      {shop && (
        <TopBar
          shop={shop}
          watching={news.watching}
          hearts={news.hearts + given}
          goal={news.goal}
          following={following}
          owner={owner}
          crowd={news.crowd}
          captions={captions}
          onFollow={() => setFollowing(!following)}
          onCrowd={() => send(order('crowd', news.crowd ? '0' : '1'))}
          onCaptions={() => setCaptions(!captions)}
          onClose={close}
        />
      )}
      {notice && (
        <p className="notice" role="status">
          {notice}
        </p>
      )}
      {captions && news.caption && <p className="caption">{news.caption}</p>}
      {news.note && !news.game && (
        <p key={news.note.id} className="note">
          <span>{news.note.label}</span>
          <strong>{news.note.value}</strong>
        </p>
      )}
      <Chats chats={news.chats} answering={news.answering} low={news.game !== null} />
      {news.game && <GameCard game={news.game} onPick={entered ? (choice) => send(say(name, String(choice))) : undefined} />}
      {product && <ProductCard number={number} product={product} onOpen={() => setBasket(true)} onBuy={buy} />}
      <FloatingHearts hearts={hearts} onDone={(id) => setHearts((old) => old.filter((heart) => heart.id !== id))} />
      <Composer
        active={entered}
        onBasket={() => setBasket(true)}
        onSend={(text) => send(say(name, text))}
        onHeart={() => {
          setGiven((count) => count + 1);
          float(1);
        }}
      />
      {basket && shop && (
        <Basket
          products={shop.products}
          onPick={(chosen) => {
            setPicked({ product: chosen, during: news.product });
            setBasket(false);
          }}
          onBuy={buy}
          onClose={() => setBasket(false)}
        />
      )}
      {!entered && !ended && <Entrance named={!owner} onEnter={enter} />}
      {ended && (
        <div className="cover" role="alert">
          <strong>{ended}</strong>
          <button className="again" onClick={() => location.reload()}>
            เข้าดูอีกครั้ง
          </button>
        </div>
      )}
    </main>
  );
}

// รับทุกอย่างของไลฟ์จนสายหลุดหรือไลฟ์จบ onLine คือต่อสายติดแล้ว
async function watch(player: Player, signal: AbortSignal, onShop: (shop: Shop) => void, onNews: (news: News) => void, onLine: () => void): Promise<void> {
  const [shop, stream] = await Promise.all([loadShop(), openStream(signal)]);
  onShop(shop);
  onLine();
  const text = new TextDecoder();
  for await (const packet of stream) {
    player.arrived(packet);
    if (packet.kind === Kind.Picture || packet.kind === Kind.KeyPicture) player.picture(packet);
    if (packet.kind === Kind.Sound) player.sound(packet);
    if (packet.kind === Kind.News) onNews(JSON.parse(text.decode(packet.bytes)));
  }
}
