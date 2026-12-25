import type { NextConfig } from 'next';
import { PHASE_DEVELOPMENT_SERVER } from 'next/constants';

// พอร์ตของ live_presenter --live เลขเดียวกับใน src/live_presenter/live_show.cpp
const live = 'http://localhost:8110';

// ใช้งานจริง live_presenter ส่งไฟล์ใน out/ เอง ส่วนตอนแก้หน้าเว็บ npm run dev ขอภาพ เสียง และแชทจากโปรแกรมที่เปิดอยู่
export default function config(phase: string): NextConfig {
  if (phase !== PHASE_DEVELOPMENT_SERVER) return { output: 'export' };
  return { rewrites: async () => [{ source: '/live/:path*', destination: `${live}/live/:path*` }] };
}
