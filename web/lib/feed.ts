// สิ่งที่ live_presenter ส่งมา ดู src/live_presenter/live_feed.h และ live_show.cpp

export type Product = { name: string; short: string; price: number };
export type Shop = { name: string; filmed: boolean; products: Product[] };
export type Chat = { id: number; name: string; text: string; mine: boolean };
// right คือข้อที่ถูก เริ่มที่ 1 และเป็น 0 จนกว่าจะเฉลย guess คือมีคำตอบถูก ไม่ใช่แค่ถามใจ
export type Game = { question: string; choices: string[]; counts: number[]; guess: boolean; revealed: boolean; right: number };
export type Note = { id: number; label: string; value: string };
export type News = {
  ready: boolean;
  notice: string;
  watching: number;
  hearts: number;
  goal: number; // หัวใจที่ชวนกันไปให้ถึง
  crowd: boolean;
  product: number; // เริ่มที่ 1
  answering: number; // id ของข้อความที่กำลังตอบ 0 คือไม่ได้ตอบใคร
  caption: string;
  game: Game | null;
  note: Note | null; // ข้อมูลที่พิธีกรเพิ่งพูดถึง
  chats: Chat[]; // เก่าไปใหม่
};

export enum Kind {
  Picture = 1,
  Sound = 2,
  News = 3,
  KeyPicture = 4, // เริ่มถอดรหัสจากภาพนี้ได้
}

// when คือวินาทีของนาฬิกาฝั่งโปรแกรมที่ควรเห็นหรือได้ยิน sent คือตอนที่ส่งออกมา
export type Packet = { kind: Kind; when: number; sent: number; bytes: Uint8Array<ArrayBuffer> };

const HEAD = 24;

export async function loadShop(): Promise<Shop> {
  const response = await fetch('/live/shop');
  if (!response.ok) throw new Error(`โหลดข้อมูลร้านไม่ได้ (${response.status})`);
  return response.json();
}

export async function order(name: 'say' | 'crowd' | 'enter' | 'heart' | 'close', text = ''): Promise<void> {
  const response = await fetch(`/live/${name}`, { method: 'POST', body: text });
  if (response.status === 429) throw new Error('พิมพ์เร็วไปนิด รอสักครู่แล้วส่งใหม่');
  if (!response.ok) throw new Error('ส่งไม่ได้ ลองอีกครั้ง');
}

// บรรทัดแรกคือชื่อ ว่างคือให้โปรแกรมตั้งให้
export const say = (name: string, text: string) => order('say', `${name}\n${text}`);

export async function openStream(signal: AbortSignal): Promise<AsyncGenerator<Packet>> {
  const response = await fetch('/live/stream', { signal });
  if (!response.ok || !response.body) throw new Error((await response.text()) || `ต่อไลฟ์ไม่ได้ (${response.status})`);
  return packets(response.body);
}

async function* packets(body: ReadableStream<Uint8Array>): AsyncGenerator<Packet> {
  const reader = body.getReader();
  const parts: Uint8Array[] = [];
  let have = 0;

  // สายส่งแบ่งเป็นท่อนตามใจ ไม่ตรงกับขอบของแต่ละชิ้น
  async function take(count: number): Promise<Uint8Array<ArrayBuffer> | null> {
    while (have < count) {
      const { done, value } = await reader.read();
      if (done) return null;
      parts.push(value);
      have += value.length;
    }
    const result = new Uint8Array(count);
    for (let filled = 0; filled < count; ) {
      const part = parts[0];
      const used = Math.min(part.length, count - filled);
      result.set(part.subarray(0, used), filled);
      filled += used;
      if (used === part.length) parts.shift();
      else parts[0] = part.subarray(used);
    }
    have -= count;
    return result;
  }

  try {
    for (;;) {
      const head = await take(HEAD);
      if (!head) return;
      const view = new DataView(head.buffer);
      const bytes = await take(view.getUint32(4, true));
      if (!bytes) return;
      yield { kind: view.getUint32(0, true), when: view.getFloat64(8, true), sent: view.getFloat64(16, true), bytes };
    }
  } finally {
    await reader.cancel().catch(() => {});
  }
}
