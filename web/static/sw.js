/* ===== SmartLedger Service Worker =====
 * 快取策略：
 *  - App shell（HTML/CSS/JS/圖示）：stale-while-revalidate（先回快取、背景更新）
 *  - Chart.js CDN：cache-first（版本固定 URL，內容不會變）
 *  - /api/*：不快取（帳目資料必須即時，離線時由前端顯示錯誤提示）
 *  - 頁面導航：network-first，離線時 fallback 到快取的首页
 */

const CACHE_NAME = "smartledger-v8";

// 安裝時預快取 App shell
const PRECACHE_URLS = [
    "/",
    "/static/style.css",
    "/static/app.js",
    "/static/theme.js",
    "/manifest.webmanifest",
    "/static/icons/icon-192.png",
    "/static/icons/icon-512.png",
];

self.addEventListener("install", (event) => {
    event.waitUntil(
        caches.open(CACHE_NAME)
            .then((cache) => cache.addAll(PRECACHE_URLS))
            .then(() => self.skipWaiting())
    );
});

// 啟用時清除舊版快取
self.addEventListener("activate", (event) => {
    event.waitUntil(
        caches.keys()
            .then((keys) => Promise.all(
                keys.filter((k) => k !== CACHE_NAME).map((k) => caches.delete(k))
            ))
            .then(() => self.clients.claim())
    );
});

self.addEventListener("fetch", (event) => {
    const req = event.request;
    if (req.method !== "GET") return;

    const url = new URL(req.url);

    // API 請求：直接走網路，不快取
    if (url.pathname.startsWith("/api/")) return;

    // Chart.js CDN：cache-first（固定版本，快取優先）
    if (url.hostname === "cdn.jsdelivr.net") {
        event.respondWith(
            caches.match(req).then((cached) => {
                if (cached) return cached;
                return fetch(req).then((res) => {
                    const copy = res.clone();
                    caches.open(CACHE_NAME).then((cache) => cache.put(req, copy));
                    return res;
                });
            }).catch(() => caches.match(req))
        );
        return;
    }

    // 同源靜態資源與頁面：stale-while-revalidate
    if (url.origin === self.location.origin) {
        event.respondWith(
            caches.match(req).then((cached) => {
                const network = fetch(req).then((res) => {
                    if (res && res.status === 200) {
                        const copy = res.clone();
                        caches.open(CACHE_NAME).then((cache) => cache.put(req, copy));
                    }
                    return res;
                }).catch(() => cached);
                return cached || network;
            })
        );
        return;
    }
});