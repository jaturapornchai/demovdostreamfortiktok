import type { Shop } from '@/lib/feed';
import { Icon } from './Icon';

type Props = {
  shop: Shop;
  watching: number;
  hearts: number;
  goal: number;
  following: boolean;
  owner: boolean;
  crowd: boolean;
  captions: boolean;
  onFollow: () => void;
  onCrowd: () => void;
  onCaptions: () => void;
  onClose: () => void;
};

// ย่อเลขหลักหมื่นขึ้นไปแบบแอปไลฟ์ เช่น 25.3K
const counted = (count: number) => (count < 10000 ? String(count) : `${(count / 1000).toFixed(1)}K`);

export function TopBar({ shop, watching, hearts, goal, following, owner, crowd, captions, onFollow, onCrowd, onCaptions, onClose }: Props) {
  return (
    <header className="top">
      <div className="row">
        <div className="shop">
          <span className="avatar" />
          <div className="names">
            <h1>{shop.name}</h1>
            <span className="likes">
              <Icon name="heart" />
              {counted(hearts)}
              {goal > 0 && `/${counted(goal)}`}
            </span>
          </div>
          <button className={following ? 'follow done' : 'follow'} aria-pressed={following} onClick={onFollow}>
            {following ? 'ติดตามแล้ว' : '+ ติดตาม'}
          </button>
        </div>
        <span className="watching" aria-label={`คนดู ${watching}`}>
          <Icon name="people" />
          {counted(watching)}
        </span>
        <button className="close" aria-label={owner ? 'ปิดไลฟ์' : 'ออกจากไลฟ์'} onClick={onClose}>
          <Icon name="close" />
        </button>
      </div>
      <div className="row tags">
        <span>พิธีกร AI</span>
        <span>โหมดทดลอง · ยังไม่ขายจริง</span>
        {shop.filmed && <span>MiniMax H3</span>}
        {owner ? (
          <button className="last" aria-pressed={crowd} onClick={onCrowd}>
            คนดูจำลอง: {crowd ? 'เปิด' : 'ปิด'}
          </button>
        ) : (
          crowd && <span className="last">มีคนดูจำลอง</span>
        )}
      </div>
      <div className="row tags">
        <button className="last" aria-pressed={captions} onClick={onCaptions}>
          คำบรรยาย: {captions ? 'เปิด' : 'ปิด'}
        </button>
      </div>
    </header>
  );
}
