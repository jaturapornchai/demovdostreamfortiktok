import type { Product } from '@/lib/feed';

const priced = (product: Product) => `฿${product.price.toLocaleString('th-TH')}`;

export function ProductCard({ number, product, onOpen, onBuy }: { number: number; product: Product; onOpen: () => void; onBuy: () => void }) {
  return (
    <section className="card" aria-label="สินค้าที่กำลังพูดถึง">
      <button className="picture" aria-label={`ดู ${product.name}`} onClick={onOpen}>
        <img src={`/live/product-${number}`} alt="" />
        <span className="number">{number}</span>
      </button>
      <h2>{product.short}</h2>
      <span className="price">{priced(product)}</span>
      <button className="buy" onClick={onBuy}>
        ซื้อเลย
      </button>
    </section>
  );
}

type BasketProps = { products: Product[]; onPick: (number: number) => void; onBuy: () => void; onClose: () => void };

export function Basket({ products, onPick, onBuy, onClose }: BasketProps) {
  return (
    <div className="veil" onClick={onClose} onKeyDown={(event) => event.key === 'Escape' && onClose()}>
      <section className="basket" role="dialog" aria-modal aria-label="สินค้าในไลฟ์" onClick={(event) => event.stopPropagation()}>
        <div className="heading">
          <h2>สินค้าในไลฟ์ ({products.length})</h2>
          <button autoFocus onClick={onClose}>
            ปิด
          </button>
        </div>
        <ul>
          {products.map((product, index) => (
            <li key={product.name}>
              <button className="picture" aria-label={`แสดง ${product.name}`} onClick={() => onPick(index + 1)}>
                <img src={`/live/product-${index + 1}`} alt="" />
              </button>
              <div>
                <h3>{product.name}</h3>
                <div className="row">
                  <span className="price">{priced(product)}</span>
                  <button className="buy" onClick={onBuy}>
                    ซื้อเลย
                  </button>
                </div>
              </div>
            </li>
          ))}
        </ul>
      </section>
    </div>
  );
}
