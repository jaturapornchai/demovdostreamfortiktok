import { type Packet, Kind } from './feed';

const RATE = 24000; // kSpeakerRate ใน voice.h
const AHEAD = 0.1; // วินาที ถอดรหัสภาพล่วงหน้าแค่นี้ ตัวถอดรหัสมีที่พักภาพจำกัด
const MOST_WAITING = 12; // ภาพที่ถอดรหัสแล้ว
const DRIFT = 1e-4; // นาฬิกาสองเครื่องเดินห่างกันได้ไม่เกินเท่านี้ วินาทีต่อวินาที

// สีแบบเดียวกับที่ตัวบีบใช้ ดู src/live_presenter/video_encoder.cpp
const COLORS: VideoColorSpaceInit = { primaries: 'bt709', transfer: 'iec61966-2-1', matrix: 'smpte170m', fullRange: false };

const now = () => performance.now() / 1000;

// ชื่อชนิดวิดีโออยู่ใน SPS ซึ่งนำหน้าภาพที่เริ่มถอดรหัสได้
function codecOf(bytes: Uint8Array): string {
  for (let i = 0; i + 6 < bytes.length; ++i) {
    if (bytes[i] === 0 && bytes[i + 1] === 0 && bytes[i + 2] === 1 && (bytes[i + 3] & 0x1f) === 7) {
      return 'avc1.' + [...bytes.subarray(i + 4, i + 7)].map((byte) => byte.toString(16).padStart(2, '0')).join('');
    }
  }
  throw new Error('ภาพเต็มไม่มีค่าตั้งต้น');
}

// เล่นภาพกับเสียงตามเวลาที่ติดมากับแต่ละชิ้น ปากจึงตรงกับเสียง
export class Player {
  private readonly screen: CanvasRenderingContext2D;
  private offset = Infinity; // นาฬิกาของเบราว์เซอร์ลบนาฬิกาของโปรแกรม
  private arrivedAt = now();
  private coded: Packet[] = [];
  private frames: VideoFrame[] = [];
  private decoder: VideoDecoder | null = null;
  private drawing = 0;
  private audio: AudioContext | null = null;
  private nextWhen = -1; // เสียงช่วงถัดไปที่ต่อเนื่องกัน และตำแหน่งบนเส้นเวลาของ audio
  private nextAt = 0;

  // delay คือเห็นและได้ยินช้ากว่ากำหนดกี่วินาที เผื่อสายส่งและเบราว์เซอร์สะดุด
  constructor(
    canvas: HTMLCanvasElement,
    private readonly delay: number,
  ) {
    this.screen = canvas.getContext('2d')!;
    this.draw();
  }

  static supported = () => 'VideoDecoder' in window;

  // ต้องเรียกจากการกดของผู้ใช้ เบราว์เซอร์ถึงยอมให้มีเสียง
  async unmute(): Promise<void> {
    this.audio ??= new AudioContext({ sampleRate: RATE, latencyHint: 'interactive' });
    await this.audio.resume();
  }

  close(): void {
    cancelAnimationFrame(this.drawing);
    if (this.decoder && this.decoder.state !== 'closed') this.decoder.close();
    this.frames.forEach((frame) => frame.close());
    this.frames = [];
    this.coded = [];
    if (this.audio?.state !== 'closed') void this.audio?.close();
  }

  // ชิ้นที่เดินทางเร็วที่สุดบอกความต่างของนาฬิกาได้แม่นที่สุด
  arrived(packet: Packet): void {
    const at = now();
    this.offset = Math.min(this.offset + DRIFT * (at - this.arrivedAt), at - packet.sent);
    this.arrivedAt = at;
  }

  picture(packet: Packet): void {
    this.coded.push(packet);
    this.decode();
    if (document.hidden) this.due()?.close(); // ไม่มีใครวาด แต่ต้องถอดรหัสต่อเนื่อง กลับมาดูจะได้เห็นทันที
  }

  sound({ when, bytes }: Packet): void {
    const audio = this.audio;
    if (audio?.state !== 'running') return;
    const samples = new Int16Array(bytes.buffer);
    const buffer = audio.createBuffer(1, samples.length, RATE);
    const channel = buffer.getChannelData(0);
    for (let i = 0; i < samples.length; ++i) channel[i] = samples[i] / 32768;

    // ช่วงที่ต่อจากช่วงก่อนต้องชนกันพอดี ไม่งั้นได้ยินเสียงแตก
    const follows = Math.abs(when - this.nextWhen) < 0.001 && this.nextAt > audio.currentTime;
    const at = follows ? this.nextAt : Math.round(this.audioTime(audio, when) * RATE) / RATE;
    this.nextWhen = when + buffer.duration;
    this.nextAt = at + buffer.duration;
    const late = Math.max(0, audio.currentTime - at);
    if (late >= buffer.duration) return;
    const source = audio.createBufferSource();
    source.buffer = buffer;
    source.connect(audio.destination);
    source.start(at + late, late);
  }

  // ตำแหน่งบนเส้นเวลาของ audio ที่ลำโพงจะเล่นตรงเวลา when พอดี
  private audioTime(audio: AudioContext, when: number): number {
    const heard = when + this.offset + this.delay;
    const { contextTime = 0, performanceTime = 0 } = audio.getOutputTimestamp();
    if (contextTime > 0) return contextTime + heard - performanceTime / 1000;
    return audio.currentTime + heard - now() - (audio.outputLatency || audio.baseLatency);
  }

  private showing = () => now() - this.offset - this.delay;

  private decode(): void {
    const until = this.showing() + AHEAD;
    while (this.coded.length > 0 && this.coded[0].when <= until) {
      const { kind, when, bytes } = this.coded.shift()!;
      const key = kind === Kind.KeyPicture;
      if (key) this.prepare(bytes);
      if (this.decoder?.state === 'configured') this.decoder.decode(new EncodedVideoChunk({ type: key ? 'key' : 'delta', timestamp: Math.round(when * 1e6), data: bytes }));
    }
  }

  // ตัวถอดรหัสที่เสียแล้วปิดตัวเอง เริ่มตัวใหม่ได้ที่ภาพเต็ม
  private prepare(bytes: Uint8Array): void {
    if (this.decoder?.state === 'configured') return;
    this.decoder = new VideoDecoder({
      output: (frame) => {
        this.frames.push(frame);
        while (this.frames.length > MOST_WAITING) this.frames.shift()!.close();
      },
      error: (problem) => console.warn('ถอดรหัสภาพไม่ได้ รอภาพเต็มถัดไป', problem),
    });
    this.decoder.configure({ codec: codecOf(bytes), optimizeForLatency: true, colorSpace: COLORS });
  }

  // ภาพล่าสุดที่ถึงเวลาแล้ว ผู้เรียกต้องปิดเอง
  private due(): VideoFrame | null {
    const showing = this.showing() * 1e6;
    let latest: VideoFrame | null = null;
    while (this.frames.length > 0 && this.frames[0].timestamp <= showing) {
      latest?.close();
      latest = this.frames.shift()!;
    }
    return latest;
  }

  private draw = (): void => {
    this.drawing = requestAnimationFrame(this.draw);
    this.decode();
    const frame = this.due();
    if (!frame) return;
    this.screen.drawImage(frame, 0, 0, this.screen.canvas.width, this.screen.canvas.height);
    frame.close();
  };
}
