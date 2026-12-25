# AGENTS.md - SmartLedger-C 專案規格與開發協作規範

本文件為 **SmartLedger-C（智慧記帳本）** 之核心規格書與 AI Agent（OpenCode）行為準則。所有組員與 AI 代理在撰寫程式碼、執行測試與操作 Git 時，皆須嚴格遵守以下規範。

> 專案演進備註：早期版本為 C11 終端機程式，現已全面移除 C 程式碼，
> 改為**純 Python 3 後端 + PWA 前端**。本文件反映當前架構。

---

## 第一部分：專案技術規格（Project Specification）

### 1. 專案概述
- **專案名稱**：SmartLedger-C（智慧記帳本）
- **開發語言**：**Python 3（僅標準函式庫，無第三方套件）** + 前端 HTML/CSS/JavaScript
- **核心目標**：打造可安裝至手機／桌面主畫面（PWA）的行動記帳系統，
  具備 CSV 永久儲存、AI 自然語言記帳（含分帳群組批量記帳）、
  即時幣別換算、決策轉盤與財務健檢功能。
- **團隊規模**：3 人小組（組員 A：後端與資料、組員 B：AI 串接、組員 C：前端／PWA 介面）。

### 2. 專案目錄結構

```text
SmartLedger-C/
├── AGENTS.md               # 本規範與規格文件
├── README.md               # 專案入口說明
├── USER_GUIDE.md           # 使用者操作說明
├── PRODUCT_SPEC.md         # 產品規格書
├── TEAM.md                 # 團隊分工
├── .gitignore              # 忽略個人資料、AI 金鑰與執行產物
├── data/                   # 所有資料檔（已部分 gitignore）
│   ├── sample.csv          # 範例帳目（供測試與初始化）
│   ├── categories.txt      # 自訂分類（進版控）
│   ├── users.json          # 註冊帳號（PBKDF2 雜湊；不提交）
│   ├── records.csv         # 舊共用帳目（僅作移轉來源，唯讀；不提交）
│   ├── records/            # 各帳號獨立帳目 <username>.csv（不提交）
│   ├── photos/             # 帳目照片（不提交）
│   ├── report/             # 各帳號報表（不提交）
│   └── shared/             # 分帳群組資料（不提交）
├── web/
│   ├── server.py           # HTTP 伺服器：頁面路由、JSON API、Cookie session、
│   │                       # 登入守衛、PWA 檔案服務、AI 串接、匯率、轉盤
│   ├── split_store.py      # 分帳群組資料模組（JSON + CSV 相容格式）
│   ├── ai_config.example.json  # 共用 AI 設定範本
│   ├── ai_config.json      # 共用 AI 設定（含金鑰，不提交）
│   ├── templates/          # login.html / index.html / join.html
│   └── static/
│       ├── app.js          # 前端主邏輯（含 SW 註冊與安裝提示）
│       ├── style.css       # Apple 淺色極簡樣式（含 PWA standalone 安全邊距）
│       ├── manifest.webmanifest  # PWA manifest
│       ├── sw.js           # Service Worker（離線快取）
│       └── icons/          # PWA 圖示（192/512/maskable/apple-touch）
└── docs/                   # 期末報告、簡報（不提交）
```

### 3. 核心資料格式
帳目以 CSV 儲存於**各帳號獨立檔**（`data/records/<username>.csv`，UTF-8、相容 Excel）；
舊共用檔 `data/records.csv` 僅作首次移轉來源（程式只複製、不改動原檔）：

```text
id,日期(YYYY-MM-DD),收支(支出/收入),分類,金額,備註,付款方式,幣別,照片
```

分帳群組以 JSON 儲存於 `data/shared/`（groups／members／expenses），
支出欄位兼容 JSON 陣列與 Python repr 兩種序列化格式（`load_expenses` 兩者皆可讀）。

### 4. 模組功能需求（Functional Requirements）
- **模組 A（後端與資料 — `web/server.py`、`web/split_store.py`）**：
  - 僅使用 Python 3 標準函式庫（`http.server`、`json`、`csv`、`urllib` 等），**禁止引入第三方套件**。
  - 帳目 CRUD、查詢、排序、統計、CSV 讀寫、照片上傳（單張上限 5MB）。
  - Cookie-session 登入；`SESSION_SECRET` 隨機產於啟動時（重啟即登出，屬預期行為）。
  - 自助註冊：PBKDF2-SHA256 雜湊密碼（120k iterations、每帳號隨機 salt，存 `data/users.json`）；
    每 IP 註冊限速 20 次/小時；示範帳號 alice／bob／carol 維持硬 Coding。
  - 登出會將目前 token 加入 `_REVOKED_TOKENS`（記憶體）立即作廢；
    token payload 含隨機 nonce，避免同秒再登入誤中作廢清單。
  - 登入守衛須排除 `/manifest.webmanifest` 與 `/sw.js`，確保 SW scope 覆蓋整個 origin。
  - AI 設定優先序：`data/user_ai/<username>.json` > 環境變數 > `web/ai_config.json`。
- **模組 B（AI 串接 — `web/server.py` 內 AI 端點）**：
  - 以 `urllib` 呼叫 OpenAI 相容 API（chat/completions），預設逾時 60 秒。
  - **自然語言記帳**：口語輸入（含多行批量）→ 模型解析為 JSON → 前端預覽確認 → 入帳。
  - **分帳 AI 記帳**：專用解析端點，輸出含付款人與平均拆分；
    付款人比對採「精確比對 → 單向包含（容忍『華』vs『小華』）」；
    非法日期回退今日；無法比對的成員該筆略過。
  - **離線安全機制（Fallback）**：連線失敗或逾時須回傳明確錯誤，前端退回手動輸入，**嚴禁未處理例外**。
- **模組 C（前端／PWA — `web/static/`）**：
  - 無組建工具、無框架；唯一外部相依為 Chart.js（CDN，SW 以 cache-first 快取）。
  - Service Worker：預快取 app shell；同源資源 stale-while-revalidate；**`/api/` 永不快取**。
  - `beforeinstallprompt` 時顯示「安裝 App」按鈕；iOS 不支援此事件，須手動加入主畫面。
  - Standalone 模式以 `env(safe-area-inset-*)` 預留瀏海／home indicator 邊距。

### 5. 安全性紅線
- **嚴禁提交**：`data/users.json`、`data/records.csv`、`data/records/`、`data/photos/`、
  `data/shared/`、`data/report/`、`data/user_ai/`、
  `web/ai_config.json` 等含個人資料或 API 金鑰的檔案（皆已列入 `.gitignore`）。
- 測試寫入 `data/` 的動作必須還原，不得污染使用者資料。
- 所有 `/api/` 端點須通過登入守衛（PWA 兩路徑除外）。

---

## 第二部分：開發與 Git 協作紅線（強制執行）

### 1. Git 分支與工作流紅線（強制執行）
- **禁止直接修改主分支**：嚴禁直接在 `main`（或 `master`）分支上進行開發、commit 或本地合併（`git merge`）。
- **每次新增功能或修復問題前，必須先建立獨立分支**：
  - 命名格式：`<type>/<簡短英文任務名稱>`（例如 `feat/pwa-support`、`fix/login-gate`、`docs/readme`）。
  - 建立指令：`git checkout -b <分支名稱>`。

### 2. 開發完成後的強制驗證（Gate Check）
在執行 `git commit` 與建立 PR 之前，**必須先完成以下驗證並確認全數通過**：
1. Python 語法檢查：`python3 -m py_compile web/server.py web/split_store.py`，確保 **0 Error**。
2. JavaScript 語法檢查：`node --check web/static/app.js` 與 `node --check web/static/sw.js`。
3. 啟動伺服器執行基本 API 煙霧測試（登入、帳目 CRUD、分帳、匯率），確認無 500 錯誤。
4. 執行 `git status` 與 `git diff` 檢查，確認無殘留個人測試資料（`records.csv` 變動）、
   執行產物或機密資訊（`ai_config.json` 內之 API Key）。
5. **驗證未通過前，嚴禁進行 Commit 或發起 PR。**

### 3. Git Commit 規範
每次提交變更時，必須嚴格遵守以下格式：
- **語言**：使用**繁體中文**生成提交訊息。
- **格式**：`<type>(<scope>): 簡短描述`（整體長度保持在 **50 個字以內**）。
- **Type 白名單**：僅能使用 `feat`、`chore`、`refactor`、`docs`、`fix` 其中之一。
- **範例**：`feat(pwa): 新增 service worker 離線快取`

### 4. Pull Request（PR）建立與人工審查規範（HITL）
驗證通過並完成 Commit 後，依序執行推送與建立 PR，**交由人類審查後再合併**：
1. 推送分支：`git push -u origin HEAD`
2. 建立 PR（將以下結構填入 PR 標題與內文）：
   - **標題格式**：`[Type] 繁體中文簡短標題`，開頭標籤 `[Type]` 僅能使用 `[Feature]`、`[Fix]`、`[refactor]`、`[docs]`、`[test]` 其中之一。
   - **內文語言**：一律使用**繁體中文**，語氣專業、簡潔。
   - **內文必要結構**（缺一不可）：
     - `【功能摘要】`：說明本次 PR 的核心目的。
     - `【主要變更內容】`：以條列式（Bullet points）列出改動，**針對每一項變更必須說明「為什麼這樣改（Why）」，而不僅是「改了什麼（What）」**。
     - `【影響範圍】`：列出受影響的模組、檔案或 API。
     - `【測試方法】`：說明執行的驗證指令與測試結果。
   - **特殊標註條件**：
     - 若涉及畫面、排版、PWA 圖示或離線行為變更，必須明確標註 **`視覺變更`** 區塊或標籤。
     - 若涉及 API 效能、快取策略或演算法優化，必須明確標註 **`效能影響`** 區塊或標籤。
3. **結束交付**：建立 PR 後，在對話中附上 PR 網址與摘要，停止後續寫入操作，等待組員人工確認與合併。
