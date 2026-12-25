# SmartLedger-C 組員分工與開發任務說明

> 更新日期：2026-12-26  
> 適用對象：SmartLedger-C 三人小組（組長 + 兩位組員）  
> 依據：[AGENTS.md](AGENTS.md) 專案規格與 Git 協作紅線

---

## 一、目前狀態

- 系統已全面移除 C 核心，統一為**純 Python 後端 + PWA 前端**
  （無任何第三方套件；`python3 web/server.py` 即可啟動）。
- 工作分支：`feat/pwa-ai-split-revamp`（含分帳 AI 記帳、移除 C、PWA 化、文件更新）。
- 功能現況詳見 [PRODUCT_SPEC.md](PRODUCT_SPEC.md) §5 與 [README.md](README.md)。

---

## 二、模組與負責人總表

依 [AGENTS.md](AGENTS.md) 的模組划分，三人各認領一個模組，**跨模組改動先開 Issue 討論**：

| 模組 | 負責人 | 允許修改的檔案 | 說明 |
|---|---|---|---|
| **A：伺服器與資料層** | 組員 A | `web/server.py`、`web/split_store.py` | HTTP 路由、登入 gate、帳目／分帳 CSV 存取 |
| **B：AI 端點** | 組員 B | `web/server.py` 的 AI 處理段落、AI prompt 相關函式 | AI 記帳解析、分帳 AI、財務健檢、智能問答 |
| **C：前端與 PWA** | 組員 C | `web/index.html`、`web/static/app.js`、`web/static/style.css`、`web/static/sw.js`、`web/static/manifest.webmanifest`、`web/static/icons/` | UI／UX、安裝提示、離線快取 |

> 模組 A／B 共用 `web/server.py`：B 只改 AI 相關函式區塊，避免同檔同時編輯。
> 組長預設認領**模組 A**；若想做 AI 或前端，對調即可，分支不用改。

**建議分支命名**：`feat/<主題>`、`fix/<主題>`、`docs/<主題>`。

---

## 三、組員 A：伺服器與資料層

**分支**：`feat/ledger-server`（範例）  
**檔案**：`web/server.py`（非 AI 段落）、`web/split_store.py`

### 要做的事

1. 帳目 CRUD：新增／修改／刪除／關鍵字查詢（`data/records.csv`，UTF-8、Excel 相容）。
2. 向後相容：舊 CSV 無 `payment`／`currency` 欄時自動補「現金」／「TWD」。
3. 分帳資料層：`split_store.py`（群組、成員、共同支出、邀請 token）。
4. 登入 gate 與 session（Cookie、7 天、重啟失效、登出即作廢）；自助註冊（PBKDF2 雜湊、每 IP 限速）；各帳號帳目／照片／報表完全隔離。
5. 照片上傳／讀取（`data/photos/`，單張 ≤ 5MB，JPG／PNG／WebP）。
6. 邊界測試：畸形輸入、非法日期、超大金額不得導致程式終止。

### 驗收條件

- `python3 -m py_compile web/server.py web/split_store.py` 通過。
- API 煙霧測試：登入 → 記帳 → 查詢 → 刪除 → 分帳建立／加入／記支出，全鏈路正常。
- `git status` 無 `data/` 個人帳目、`web/ai_config.json`、`data/user_ai/`。

---

## 四、組員 B：AI 端點

**分支**：`feat/ai-endpoints`（範例）  
**檔案**：`web/server.py` 的 AI 處理函式、prompt 樣板

### 要做的事

1. **自然語言記帳**：組 prompt 要求模型回純 JSON（date、type、category、amount、note、payment、currency），解析後回前端預覽，**確認後才入帳**。
2. **分帳 AI 記帳**：解析付款人與分帳成員；付款人比對「精確 → 單向包含」；非法日期回退今日；無法比對的筆略過並提示。
3. **財務健檢**：彙整各分類消費，產出約 150 字繁體中文分析。
4. **智能問答**：以實際帳目回答自然語言提問。
5. **逾時與離線安全**：預設逾時 60 秒；連線失敗或回傳異常時回錯誤提示、前端退回手動模式，**嚴禁崩潰**。
6. AI 設定優先序：`data/user_ai/<帳號>.json` > 環境變數 > `web/ai_config.json`。

### 驗收條件

- 無模型端點時，所有 AI 端點回明確錯誤提示，伺服器存活、手動功能不受影響。
- 畸形 JSON 回覆、超時、非 UTF-8 回覆皆不崩潰。
- API 金鑰**永不 commit**（`web/ai_config.json`、`data/user_ai/` 已列入 `.gitignore`）。

---

## 五、組員 C：前端與 PWA

**分支**：`feat/frontend-pwa`（範例）  
**檔案**：`web/index.html`、`web/static/` 全部

### 要做的事

1. 響應式版面（手機優先）；Apple 淺色極簡風格、收斂 emoji。
2. 帳目列表、總覽、月度統計、分類管理（含 emoji 圖示）、照片預覽。
3. AI 助手 UI：解析預覽確認流程、財務健檢、智能問答；分帳 AI 記帳模態框。
4. PWA：`manifest.webmanifest`、`sw.js`（`/api/` 永不快取）、`beforeinstallprompt` 安裝按鈕、iOS「加入主畫面」指引、standalone 安全邊距。
5. 決策轉盤、幣別換算頁面。

### 驗收條件

- `node --check web/static/app.js web/static/sw.js` 通過。
- Lighthouse（或手動）確認 PWA 可安裝：manifest 圖示齊全、SW 註冊成功。
- 手機實測：安裝後全螢幕、無 horizontal scroll；斷線時介面可開啟。
- PR 內標註 **`視覺變更`**（若有版面／顏色／排版改動）。

---

## 六、共同開發流程（每個人都要做）

```bash
git fetch --all
git checkout <自己負責的分支>
# 若本機沒有該分支：
# git checkout -b <分支名> origin/main
```

1. **只改自己分支、只改自己負責的檔案**（跨模組先討論）。
2. 不要直接在 `main` 開發、commit 或本地 `git merge`。
3. 若 `main` 有更新：`git fetch` 後 `git rebase origin/main`，或告知組長處理。
4. Commit 前 Gate Check（全部通過才能 commit）：
   - [ ] `python3 -m py_compile web/server.py web/split_store.py`：0 error
   - [ ] `node --check web/static/app.js web/static/sw.js`：0 error
   - [ ] API 煙霧測試通過（登入、記帳、分帳至少一輪）
   - [ ] `git status`、`git diff` 無 `data/` 個人帳目、`web/ai_config.json`、`data/user_ai/`
5. Commit 訊息：
   - 繁體中文
   - 格式：`Type: 簡短描述`（例如 `feat: 新增帳目功能`），≤ 50 字
   - Type 僅限：`feat`、`chore`、`refactor`、`docs`、`fix`
6. 完成後：
   ```bash
   git push -u origin HEAD
   ```
   開 PR，貼下方內文模板，標註特殊變更，然後停下來等人類審查合併。

---

## 七、PR 內文模板（直接複製）

````markdown
【功能摘要】
說明本次 PR 的核心目的。

【主要變更內容】
- 變更一：做了什麼；為什麼這樣改（Why）。
- 變更二：做了什麼；為什麼這樣改（Why）。

【影響範圍】
- 檔案：列出受影響檔案。
- 模組／API：列出受影響端點或函式。

【測試方法】
- `python3 -m py_compile`／`node --check`：結果。
- API 煙霧測試指令與結果。
- `git status` / `git diff`：無殘留資料檔與機密資訊。

`視覺變更`（若有版面、排版或顏色改動才填）
- 說明改了什麼畫面／顏色。

`效能影響`（若有演算法或快取策略改動才填）
- 說明影響。
````

**PR 標題格式**：`[Type] 繁體中文簡短標題`  
Type 僅限：`[Feature]`、`[Fix]`、`[refactor]`、`[docs]`、`[test]`

---

## 八、重要提醒

- `data/users.json`（註冊帳號雜湊）、`data/records/`（各帳號帳目）等皆已列入 `.gitignore`，**絕對不要 commit**。
- `web/ai_config.json` 與 `data/user_ai/` 含 API 金鑰，已列入 `.gitignore`，**絕對不要 commit**。
- `data/` 下除 `sample.csv`、`categories.txt` 外皆為個人資料（已忽略），不要 commit。
- 三人不要同時改同一個檔案；`web/server.py` 由 A 主導、B 僅改 AI 段落。
- 任何 commit 前都要跑 Gate Check；未通過不要 commit 或開 PR。
- 開完 PR 後停止寫入，等待組員人工審查與合併。
- 部署到公開雲端前，確認註冊帳號弱密碼風險已知悉（示範帳號預設密碼 1234，正式使用應告知朋友自設強密碼；見 [PRODUCT_SPEC.md](PRODUCT_SPEC.md) §7）。
