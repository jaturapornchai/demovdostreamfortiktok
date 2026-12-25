import type { Metadata, Viewport } from 'next';
import type { ReactNode } from 'react';
import './globals.css';

const title = 'ไลฟ์ขายของกับพิธีกร AI (โหมดทดลอง)';
const description = 'ลองคุยกับพิธีกร AI ที่อ่านแชทออกเสียง ตอบคำถาม และแนะนำสินค้าสดๆ ร้าน สินค้า และราคาเป็นข้อมูลตัวอย่าง';

// ร้านและราคาเป็นข้อมูลตัวอย่าง จึงไม่ให้ขึ้นในผลค้นหา
export const metadata: Metadata = { title, description, openGraph: { title, description, locale: 'th_TH', type: 'website' }, robots: { index: false }, icons: { icon: '/live/product-1' } };
export const viewport: Viewport = { themeColor: '#000000' };

export default function Layout({ children }: { children: ReactNode }) {
  return (
    <html lang="th">
      <body>{children}</body>
    </html>
  );
}
