# SmartLedger-C（智慧記帳本）

> 以 **C11** 打造的核心帳務引擎，搭配 **Web 前端**與 **macOS 一鍵啟動 App**，
> 並串接**本地端 AI 模型**實現「自然語言記帳」與「財務健檢」的記帳系統。

C 核心與 Web 前端**共用同一份 `data/records.csv`**，兩邊記的帳互通，
資料完全留在自己電腦上，不依賴雲端服務。

---

## 目錄

- [功能特色](#功能特色)
- [系統架構](#系統架構)
- [目錄結構](#目錄結構)
- [快速開始](#快速開始)
- [AI 設定](#ai-設定)
- [資料檔案說明](#資料檔案說明)
- [文件](#文件)

---

## 功能特色

### 核心帳務（C11）
- 動態陣列管理（`malloc`／`realloc` 自動擴容），CSV 永久儲存（UTF-8、相容 Excel）
- 帳目 CRUD：新增、依 ID 修改／刪除、關鍵字查詢、依日期／金額排序
- 收支類型（支出／收入）、分類、備註、**付款方式**（現金／銀行／信用卡）、**幣別**
- 月度統計、報表匯出（`data/report.txt`）、分類管理（最多 32 個自訂分類）

### 本地 AI 整合
- **自然語言記帳**：口語輸入（甚至多行批量）→ 模型解析為 JSON → 預覽確認入帳
- **AI 財務健檢**：彙整各分類消費，自動產出繁體中文理財分析與建議
- **AI 智能問答**：直接以自然語言詢問帳目資料（例如「我花多少錢在五十嵐」）
- 離線安全機制：連線逾時即提示並退回手動輸入，**不會崩潰**

### Web 前端（Python 3 內建伺服器，零第三方套件）
- Apple 淺色極簡風格、手機版響應式版面
- 測試帳號登入（Alice／Bob／Carol），各帳號資料獨立
- 帳目**照片**：拍照或上傳（單張上限 5MB），與帳目綁定
- **分帳群組**：建立群組、邀請連結、群組共同支出與成員管理
- **即時幣別換算**：帳目逐筆顯示外幣折算 TWD，統計區間篩選
- **決策轉盤**：可自訂選項的隨機決策工具
- **自備 AI 端點**：每位登入者可依帳號儲存自己的模型端點與金鑰

### macOS 一鍵啟動 App
- `SmartLedger.app` 雙擊即用：自動檢查 Python 3、啟動本地伺服器、開啟瀏覽器
- 伺服器已在運行時會偵測並直接開啟瀏覽器，不會重複啟動

---

## 系統架構

```text
┌─────────────────────────────────────────────────────┐
│                   使用者介面層                        │
│  ┌──────────────┐  ┌──────────────┐  ┌────────────┐ │
│  │ 終端機 CLI    │  │ Web 前端      │  │ SmartLedger│ │
│  │ (src/ui.c)   │  │ (web/)       │  │ .app 啟動器 │ │
│  └──────┬───────┘  └──────┬───────┘  └─────┬──────┘ │
└─────────┼─────────────────┼────────────────┼────────┘
          │                 │                │
┌─────────▼─────────────────▼────────────────▼────────┐
│                   核心邏輯層                          │
│  ledger.c（帳務／CSV）  ai_bridge.c（AI）            │
│  currency.c（換算）     wheel.c（轉盤）              │
└─────────────────────────┬───────────────────────────┘
                          │
┌─────────────────────────▼───────────────────────────┐
│              資料層（data/，本機儲存）                │
│  records.csv  categories.txt  photos/  shared/      │
└─────────────────────────────────────────────────────┘
          │
┌─────────▼───────────────────────────────────────────┐
│   本地端 AI 模型（OpenAI 相容 API，如 Ollama／       │
│   LM Studio；設定讀取自 config.h 或 Web AI 設定）    │
└─────────────────────────────────────────────────────┘
```

- **C 版**：終端機直接操作，所有邏輯在 `src/*.c`。
- **Web 版**：`web/server.py` 以 Python 內建 `http.server` 提供頁面與 API，
  直接讀寫與 C 版**相同格式**的 CSV，因此兩邊資料互通。
- **App**：僅是啟動器腳本封裝，實際運行的還是 Web 版伺服器。

---

## 目錄結構

```text
SmartLedger-C/
├── AGENTS.md               # 專案規格與 AI Agent 協作規範
├── USER_GUIDE.md           # 使用者操作說明（End-user 文件）
├── TEAM.md                 # 團隊分工與協作說明
├── Makefile                # C 版編譯腳本（gcc -Wall -Wextra -std=c11）
├── SmartLedger.app/        # macOS 一鍵啟動 App
├── data/                   # 所有資料檔（帳目、分類、照片、分帳…）
│   ├── records.csv         # 主要帳目資料（C 版與 Web 版共用）
│   ├── sample.csv          # 範例帳目（供測試與初始化）
│   ├── categories.txt      # 自訂分類（一行一個，C／Web 共用）
│   ├── photos/             # 帳目照片（已 gitignore）
│   └── shared/             # 分帳群組資料（已 gitignore）
├── include/                # C 標頭檔
│   ├── ledger.h            # 資料結構與帳務 API
│   ├── ai_bridge.h         # AI 串接 API
│   ├── currency.h          # 幣別換算 API
│   ├── wheel.h             # 決策轉盤 API
│   ├── ui.h                # 終端機介面 API
│   ├── config.example.h    # AI 設定範本（複製為 config.h 使用）
│   ├── config.h            # 實際 AI 設定（已 gitignore）
│   └── cJSON.h             # 第三方 JSON 解析庫
├── src/                    # C 實作檔
│   ├── main.c              # 進入點與狀態機迴圈
│   ├── ledger.c            # 動態陣列、排序、CSV 讀寫
│   ├── ai_bridge.c         # libcurl HTTP + Prompt 組裝
│   ├── currency.c          # 即時匯率換算
│   ├── wheel.c             # 決策轉盤核心
│   ├── ui.c                # 選單、顏色、圖表
│   └── cJSON.c             # cJSON 實作
├── web/                    # Web 前端
│   ├── server.py           # 本地伺服器（Python 3，無第三方相依）
│   ├── split_store.py      # 分帳群組資料模組
│   ├── ai_config.example.json  # Web AI 設定範本
│   ├── ai_config.json      # Web AI 設定（已 gitignore）
│   ├── templates/          # HTML 模板（登入、主頁、加入群組）
│   └── static/             # CSS／JS
├── scripts/                #  demos 與輔助腳本
├── tools/                  # 工具（make_icon.py 產生 App 圖示）
└── docs/                   # 期末報告、簡報等文件
```

---

## 快速開始

### 需求
- macOS（C 版編譯與 App；Linux 亦可編譯 C 版）
- **gcc** 或 **clang**（C11）
- **libcurl**（AI 功能；`brew install curl`）
- **Python 3**（Web 版與 App，macOS 通常已內建）
- 選擇性：本地端 AI 模型（Ollama、LM Studio 等 OpenAI 相容 API）

### 方式一：Web 版（推薦）

```bash
python3 web/server.py
# 瀏覽器開啟 http://localhost:8080
```

或使用一鍵 App：於 Finder **雙擊 `SmartLedger.app`** 即可。

### 方式二：C 終端機版

```bash
make            # 編譯出 ./smartledger
./smartledger   # 啟動終端機選單
```

### 方式三：一鍵啟動 App

雙擊 `SmartLedger.app`：自動檢查環境 → 啟動伺服器 → 開啟瀏覽器。
若伺服器已在運行，會跳出對話框選擇「在瀏覽器開啟」或「結束程式」。

### 常用指令

| 指令 | 說明 |
|---|---|
| `make` | 編譯 C 版 |
| `make test` | 編譯並執行基礎煙霧測試 |
| `make clean` | 清除編譯產物 |
| `./smartledger` | 啟動終端機版 |
| `./smartledger spin "A\|B\|C"` | 直接執行決策轉盤 |
| `python3 web/server.py` | 啟動 Web 版伺服器 |
| `python3 tools/make_icon.py` | 重新產生 App 圖示 |

---

## AI 設定

AI 功能需要一個 **OpenAI 相容的模型端點**（例如本機執行的 Ollama／LM Studio）。
設定讀取優先序：

```
Web 版：使用者自備設定（依帳號） > 環境變數 > web/ai_config.json > include/config.h
C  版：                                          include/config.h
```

### C 版

```bash
cp include/config.example.h include/config.h
# 編輯 config.h，填入 base URL、模型名稱、（選用）API 金鑰
```

### Web 版

```bash
cp web/ai_config.example.json web/ai_config.json
# 編輯 ai_config.json；或登入後於網頁「AI 設定」頁面自行填寫
```

> **注意**：`config.h` 與 `ai_config.json` 均已列入 `.gitignore`，
> 內含 API 金鑰等敏感資訊，**請勿提交**。
> 未設定 AI 時，系統仍可正常記帳，AI 相關功能會提示並退回手動模式。

---

## 資料檔案說明

| 檔案 | 說明 | 進版控 |
|---|---|---|
| `data/records.csv` | 主要帳目（id、日期、收支、分類、金額、備註、付款方式、幣別、照片） | 是（範例）／否（個人） |
| `data/sample.csv` | 範例帳目，供初始化與測試參考 | 是 |
| `data/categories.txt` | 自訂分類，一行一個（C／Web 共用） | 是 |
| `data/category_icons.json` | 分類圖示（Web 版專用） | 是 |
| `data/report.txt` | 匯出的文字報表 | 否 |
| `data/photos/` | 帳目照片 | 否 |
| `data/shared/` | 分帳群組（groups／members／expenses） | 否 |
| `data/user_ai/` | 各帳號自備 AI 設定（含金鑰） | 否 |
| `data/wheel_options.txt` | 決策轉盤選項 | 否 |
| `data/rates_cache.json` | 匯率快取 | 是 |

CSV 格式與 Excel 相容（UTF-8），可直接用試算表軟體開啟。

---

## 文件

| 文件 | 內容 |
|---|---|
| [PRODUCT_SPEC.md](PRODUCT_SPEC.md) | **產品規格書**：產品定位、目標用戶、功能規格、非功能需求與版本路線圖 |
| [USER_GUIDE.md](USER_GUIDE.md) | **使用者操作說明**：Web 版、App、終端機版的完整使用教學與 FAQ |
| [AGENTS.md](AGENTS.md) | 專案技術規格與 AI Agent 協作規範（Git 紅線、Commit／PR 格式） |
| [TEAM.md](TEAM.md) | 團隊分工說明 |
| [docs/](docs/) | 期末報告與簡報 |

---

## 開發協作簡要

本專案採**分支開發 + PR 人工審查**流程，詳細紅線請見 [AGENTS.md](AGENTS.md)：

- 禁止直接修改 `main`，一律開分支（`feat/...`、`fix/...`、`docs/...`）
- Commit 訊息：`[Type]: 簡短描述`（繁體中文，50 字內）
- Commit 前必須通過 `make` 建置與測試（0 Error、無嚴重 Warning）
- PR 內文需含【功能摘要】【主要變更內容】【影響範圍】【測試方法】