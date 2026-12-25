# SmartLedger-C（智慧記帳本）

> **純 Python 後端 + PWA（Progressive Web App）前端**的行動版記帳系統，
> 串接**AI 模型**實現「自然語言記帳」、「分帳 AI 記帳」與「財務健檢」。
> 可安裝到手機／桌面主畫面，離線仍能開啟、支援安裝提示與主畫面圖示。

資料完全存放在自己電腦（或自行部署的伺服器）的 `data/` 資料夾，
不依賴任何雲端帳務服務。

> History：本專案早期以 C11 打造終端機核心帳務引擎，現已全面移除 C 程式碼，
> 改由 Python 3（僅標準函式庫）實作伺服器，並以 PWA 提供行動裝置體驗。

---

## 目錄

- [功能特色](#功能特色)
- [系統架構](#系統架構)
- [目錄結構](#目錄結構)
- [快速開始](#快速開始)
- [PWA 安裝到主畫面](#pwa-安裝到主畫面)
- [AI 設定](#ai-設定)
- [資料檔案說明](#資料檔案說明)
- [文件](#文件)

---

## 功能特色

### 帳務核心（Python 3，零第三方套件）
- CSV 永久儲存（UTF-8、相容 Excel），自動建檔
- 帳目 CRUD：新增、修改、刪除、關鍵字查詢、依日期／金額排序
- 收支類型（支出／收入）、分類、備註、**付款方式**（現金／銀行／信用卡）、**幣別**
- 月度統計、圖表（Chart.js）、分類管理（自訂分類與圖示）
- 帳目**照片**：拍照或上傳（單張上限 5MB），與帳目綁定

### 本地 AI 整合（OpenAI 相容 API）
- **自然語言記帳**：口語輸入（甚至多行批量）→ 模型解析為 JSON → 預覽確認入帳
- **分帳 AI 記帳**：在分帳群組中以自然語言批量記帳，自動比對付款成員、平均拆分
- **AI 財務健檢**：彙整各分類消費，自動產出繁體中文理財分析與建議
- **AI 智能問答**：以自然語言詢問帳目資料（例如「我花多少錢在五十嵐」）
- 離線安全機制：連線逾時即提示並退回手動輸入，**不會崩潰**

### Web 前端（PWA）
- Apple 淺色極簡風格、手機版響應式版面
- **PWA 支援**：manifest + service worker，可安裝到主畫面、離線快取 app shell
- 測試帳號登入（Alice／Bob／Carol）或**自行註冊新帳號**，各帳號資料完全獨立
- **分帳群組**：建立群組、邀請連結、群組共同支出與成員管理
- **即時幣別換算**：即時匯率 API，帳目顯示外幣折算 TWD，統計區間篩選（含快取）
- **決策轉盤**：可自訂選項的隨機決策工具

### 部署
- 伺服器僅使用 Python 3 標準函式庫，無任何第三方相依
- 可直接本機執行，也可部署到任何可執行 Python 的free hosting

---

## 系統架構

```text
┌─────────────────────────────────────────────────────┐
│                  PWA 前端（web/static/）              │
│  index.html ─ app.js ─ style.css                    │
│  manifest.webmanifest ─ sw.js（離線快取）─ icons/    │
└──────────────────────────┬──────────────────────────┘
                           │ HTTP（JSON API + Cookie session）
┌──────────────────────────▼──────────────────────────┐
│            Python 後端（web/server.py）              │
│  帳務／CSV    split_store.py（分帳群組）             │
│  匯率換算     決策轉盤          AI 串接               │
└──────────────────────────┬──────────────────────────┘
                           │
┌──────────────────────────▼──────────────────────────┐
│              資料層（data/，本機儲存）                │
│  users.json  records/<user>.csv  categories.txt     │
│  photos/  shared/  report/<user>.txt                │
└─────────────────────────────────────────────────────┘
                           │
┌──────────────────────────▼──────────────────────────┐
│   AI 模型（OpenAI 相容 API；設定讀取自使用者自備      │
│   > 環境變數 > web/ai_config.json）                  │
└─────────────────────────────────────────────────────┘
```

- **後端**：`web/server.py` 以 Python 內建 `http.server` 提供頁面、API 與 PWA 檔案，
  直接讀寫 `data/` 下的 CSV／JSON 檔案。
- **前端**：純 HTML/CSS/JS（無組建工具），唯一外部相依為 Chart.js（CDN，
  service worker 會快取）。
- **PWA**：`/manifest.webmanifest` 與 `/sw.js` 由後端直接服務，
  SW scope 涵蓋整個 origin；`/api/` 永不快取。

---

## 目錄結構

```text
SmartLedger-C/
├── AGENTS.md               # 專案規格與 AI Agent 協作規範
├── USER_GUIDE.md           # 使用者操作說明（End-user 文件）
├── PRODUCT_SPEC.md         # 產品規格書
├── TEAM.md                 # 團隊分工與協作說明
├── .gitignore              # 忽略資料檔、AI 金鑰與執行產物
├── data/                   # 所有資料檔（帳目、分類、照片、分帳…）
│   ├── users.json          # 註冊帳號（PBKDF2 雜湊密碼；已 gitignore）
│   ├── records.csv         # 舊共用帳目（僅作移轉來源，唯讀）
│   ├── records/            # 各帳號獨立帳目 <username>.csv（已 gitignore）
│   ├── sample.csv          # 範例帳目（供測試與初始化）
│   ├── categories.txt      # 自訂分類（一行一個）
│   ├── photos/             # 帳目照片（含各帳號子目錄；已 gitignore）
│   ├── report/             # 各帳號報表 <username>.txt（已 gitignore）
│   └── shared/             # 分帳群組資料（已 gitignore）
├── web/                    # 後端 + 前端
│   ├── server.py           # 本地伺服器（Python 3，無第三方相依）
│   ├── split_store.py      # 分帳群組資料模組
│   ├── ai_config.example.json  # AI 設定範本
│   ├── ai_config.json      # 共用 AI 設定（已 gitignore）
│   ├── templates/          # HTML 模板（登入、主頁、加入群組）
│   └── static/             # CSS／JS／PWA 資源
│       ├── app.js          # 前端主邏輯
│       ├── style.css       # 樣式
│       ├── manifest.webmanifest  # PWA manifest
│       ├── sw.js           # Service Worker（離線快取）
│       └── icons/          # PWA 圖示（192/512/maskable/apple-touch）
└── docs/                   # 期末報告、簡報等文件
```

---

## 快速開始

### 需求
- **Python 3**（macOS／Linux 通常已內建；無任何第三方套件）
- 選擇性：AI 模型端點（Ollama、LM Studio 等 OpenAI 相容 API）

### 啟動

```bash
python3 web/server.py
# 瀏覽器開啟 http://localhost:8080
```

使用測試帳號登入：**`alice`／`bob`／`carol`**，密碼均為 **`1234`**；
或在登入頁切換「註冊」分頁**自建帳號**（帳號 3–20 字元小寫英數／`-`／`_`，密碼至少 6 字元）。
每個帳號的帳目、照片、報表彼此獨立，互相看不到。

> 本系統所有資料都存放在**自己電腦**的 `data/` 資料夾中，不會上傳到任何雲端。

---

## PWA 安裝到主畫面

### Android／Chrome（桌面）
1. 開啟 <http://localhost:8080>（或部署後的網址）並登入。
2. 右上角出現「**安裝 App**」按鈕，點擊即可安裝；
   或使用 Chrome 網址列右側的安裝圖示。

### iOS／Safari
1. 用 Safari 開啟網站。
2. 點分享圖示 → **加入主畫面**。
3. 主畫面即出現 SmartLedger 圖示，全螢幕執行（standalone）。

### 離線行為
- 已安裝後，app shell（HTML/CSS/JS/圖示）會由 service worker 快取，
  **斷線時仍可開啟介面**；但 API（帳目資料、AI）需要網路。
- Chart.js 來自 CDN，首次載入後即被快取。

---

## AI 設定

AI 功能需要一個 **OpenAI 相容的模型端點**（例如本機執行的 Ollama／LM Studio）。
設定讀取優先序：

```
使用者自備設定（data/user_ai/<username>.json） > 環境變數 > web/ai_config.json
```

### 全局設定

```bash
cp web/ai_config.example.json web/ai_config.json
# 編輯 ai_config.json，填入 base URL、模型名稱、（選用）API 金鑰
```

### 使用者自備（每位登入者）

登入後於網頁「AI 設定」頁面填寫，僅對該帳號生效，優先於全局設定。

> **注意**：`ai_config.json` 與 `data/user_ai/` 均已列入 `.gitignore`，
> 內含 API 金鑰等敏感資訊，**請勿提交**。
> 未設定 AI 時，系統仍可正常記帳，AI 相關功能會提示並退回手動模式。

---

## 資料檔案說明

| 檔案 | 說明 | 進版控 |
|---|---|---|
| `data/users.json` | 註冊帳號清單（username、顯示名、PBKDF2-SHA256 密碼雜湊＋隨機 salt） | 否 |
| `data/records.csv` | 舊共用帳目（首次使用時延遲移轉到各帳號獨立檔，原檔不再改動） | 否（個人） |
| `data/records/<username>.csv` | 各帳號獨立帳目（id、日期、收支、分類、金額、備註、付款方式、幣別、照片） | 否 |
| `data/sample.csv` | 範例帳目，供初始化與測試參考 | 是 |
| `data/categories.txt` | 自訂分類，一行一個 | 是 |
| `data/category_icons.json` | 分類圖示 | 否 |
| `data/report.txt` | 匯出的文字報表（舊共用路徑） | 否 |
| `data/report/<username>.txt` | 各帳號獨立報表 | 否 |
| `data/photos/` | 帳目照片（註冊帳號存於 `photos/<username>/`） | 否 |
| `data/shared/` | 分帳群組（groups／members／expenses） | 否 |
| `data/user_ai/` | 各帳號自備 AI 設定（含金鑰） | 否 |
| `data/wheel_options.txt` | 決策轉盤選項 | 否 |
| `data/rates_cache.json` | 匯率快取 | 否 |

CSV 格式與 Excel 相容（UTF-8），可直接用試算表軟體開啟。

---

## 文件

| 文件 | 內容 |
|---|---|
| [PRODUCT_SPEC.md](PRODUCT_SPEC.md) | **產品規格書**：產品定位、目標用戶、功能規格、非功能需求與版本路線圖 |
| [USER_GUIDE.md](USER_GUIDE.md) | **使用者操作說明**：登入、記帳、AI、分帳、PWA 安裝與 FAQ |
| [AGENTS.md](AGENTS.md) | 專案技術規格與 AI Agent 協作規範（Git 紅線、Commit／PR 格式） |
| [TEAM.md](TEAM.md) | 團隊分工說明 |
| [docs/](docs/) | 期末報告與簡報 |

---

## 開發協作簡要

本專案採**分支開發 + PR 人工審查**流程，詳細紅線請見 [AGENTS.md](AGENTS.md)：

- 禁止直接修改 `main`，一律開分支（`feat/...`、`fix/...`、`docs/...`）
- Commit 訊息：`[Type]: 簡短描述`（繁體中文，50 字內）
- Commit 前必須通過語法檢查（`python3 -m py_compile`、`node --check`）與基本 API 煙霧測試
- PR 內文需含【功能摘要】【主要變更內容】【影響範圍】【測試方法】
