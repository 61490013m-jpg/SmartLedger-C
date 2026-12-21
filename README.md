# AGENTS.md - SmartLedger-C 專案規格與開發協作規範

本文件為 **SmartLedger-C（智慧終端機記帳本）** 之核心規格書與 AI Agent（OpenCode）行為準則。所有組員與 AI 代理在撰寫程式碼、執行測試與操作 Git 時，皆須嚴格遵守以下規範。

---

## 第一部分：專案技術規格（Project Specification）

### 1. 專案概述
- **專案名稱**：SmartLedger-C
- **開發語言**：C 語言（C11 標準，編譯參數需包含 `-Wall -Wextra -std=c11`）
- **核心目標**：打造一款具備動態資料結構管理、CSV 永久儲存、終端機視覺化報表，並串接**本地端 AI 模型**實現「自然語言記帳」與「財務健檢」的命令列記帳系統。
- **團隊規模**：3 人小組（組員 A：核心與檔案、組員 B：AI 串接、組員 C：終端機介面與報表）。

### 2. 專案目錄結構
嚴格遵守標頭檔（`.h`）與實作檔（`.c`）分離之模組化設計：

```text
SmartLedger-C/
├── AGENTS.md             # 本規範與規格文件
├── Makefile              # 自動化編譯與測試腳本
├── .gitignore            # 忽略編譯產物、測試 CSV 與 config.h
├── data/
│   └── sample.csv        # 範例帳目資料（供測試與初始化參考）
├── include/
│   ├── config.example.h  # 本地模型 API 設定範本（實際使用需複製為 config.h）
│   ├── ledger.h          # 資料結構定義與帳目增刪改查宣告
│   ├── ai_bridge.h       # 本地模型 API 串接與 JSON 解析宣告
│   ├── ui.h              # 終端機介面、輸入防呆與長條圖宣告
│   └── cJSON.h           # 第三方輕量級 JSON 解析函式庫
└── src/
    ├── main.c            # 主程式進入點與狀態機迴圈
    ├── ledger.c          # 動態記憶體管理、排序、CSV 讀寫實作
    ├── ai_bridge.c       # libcurl HTTP 請求與 Prompt 組裝實作
    ├── ui.c              # 選單渲染、顏色控制與統計圖表實作
    └── cJSON.c           # cJSON 實作檔
```

### 3. 核心資料結構（`include/ledger.h`）
所有模組必須共用以下標準結構，禁止私自更改欄位名稱與型別：

```c
typedef enum {
    TYPE_EXPENSE = 0, // 支出
    TYPE_INCOME = 1   // 收入
} RecordType;

typedef struct {
    int id;                 // 唯一流水號
    char date[12];          // 日期格式：YYYY-MM-DD
    RecordType type;        // 收支類型
    char category[32];      // 分類（飲食、交通、娛樂、薪資等）
    double amount;          // 金額
    char note[128];         // 備註說明
} Record;

typedef struct {
    Record *items;          // 動態陣列指標
    size_t count;           // 目前筆數
    size_t capacity;        // 目前配置容量（滿了自動 realloc 兩倍）
} Ledger;
```

### 4. 模組功能需求（Functional Requirements）
- **模組 A（核心帳務與檔案系統 - `ledger.c`）**：
  - 使用 `malloc` / `realloc` 管理動態陣列，程式結束前必須完整 `free` 避免 Memory Leak。
  - 支援帳目 CRUD（新增、依 ID 修改/刪除、關鍵字查詢）及 `qsort` 排序（依金額或日期）。
  - 自動讀寫 `data/records.csv`（UTF-8 編碼，相容 Excel 格式）。
- **模組 B（本地 AI 模型整合 - `ai_bridge.c`）**：
  - 使用 `libcurl` 發送 HTTP POST 請求至本地端 OpenAI 相容 API（端點設定讀取自 `config.h`）。
  - **自然語言記帳**：將口語輸入轉為純 JSON 格式（含日期、類型、分類、金額、備註），並以 `cJSON` 解析入帳。
  - **AI 財務健檢**：彙整各分類消費金額，請求模型產出約 150 字繁體中文理財分析。
  - **離線安全機制（Fallback）**：設定連線 Timeout（5 秒），若連線失敗或回傳異常，須印出提示並退回手動輸入，**嚴禁程式崩潰（Segfault）**。
- **模組 C（終端機介面與報表 - `ui.c`）**：
  - **安全輸入規範**：嚴禁直接使用裸 `scanf` 讀取數值，必須統一使用 `fgets` 搭配 `strtol` / `strtod` 防止無窮迴圈與緩衝區溢位。
  - **視覺化報表**：以 ASCII 字元繪製各分類支出百分比長條圖，並支援預算超支顏色警告（ANSI Escape Codes：80% 黃字、100% 紅字）。

---

## 第二部分：開發與 Git 協作紅線（強制執行）

### 1. Git 分支與工作流紅線（強制執行）
- **禁止直接修改主分支**：嚴禁直接在 `main`（或 `master`）分支上進行開發、commit 或本地合併（`git merge`）。
- **每次新增功能或修復問題前，必須先建立獨立分支**：
  - 命名格式：`<type>/<簡短英文任務名稱>`（例如 `feat/core-ledger`、`feat/ai-bridge`、`fix/memory-leak`、`refactor/ui-input`）。
  - 建立指令：`git checkout -b <分支名稱>`。

### 2. 開發完成後的強制驗證（Gate Check）
在執行 `git commit` 與建立 PR 之前，**必須先完成以下驗證並確認全數通過**：
1. 執行專案建置指令（如 `make` 或 `gcc -Wall -Wextra -std=c11 ...`），確保 **0 Error** 且無嚴重 Warning。
2. 執行對應模組的單元測試或邊界測試（確認無記憶體洩漏與指標越界）。
3. 執行 `git status` 與 `git diff` 檢查，確認無殘留執行檔（`*.exe`、`*.o`）、個人測試用 `records.csv` 或機密資訊（`config.h` 內之伺服器 IP / API Key）。
4. **驗證未通過前，嚴禁進行 Commit 或發起 PR。**

### 3. Git Commit 規範
每次提交變更時，必須嚴格遵守以下格式：
- **語言**：使用**繁體中文**生成提交訊息。
- **格式**：`[Type]: 簡短描述`（整體長度保持在 **50 個字以內**）。
- **Type 白名單**：僅能使用 `feat`、`chore`、`refactor`、`docs`、`fix` 其中之一。
- **範例**：`feat: 新增動態陣列自動擴容與 CSV 匯出功能`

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
     - 若涉及終端機畫面、排版或顏色變更，必須明確標註 **`視覺變更`** 區塊或標籤。
     - 若涉及記憶體配置或演算法效率優化，必須明確標註 **`效能影響`** 區塊或標籤。
3. **結束交付**：建立 PR 後，在對話中附上 PR 網址與摘要，停止後續寫入操作，等待組員人工確認與合併。

---

## 第三部分：Web 版與 macOS 一鍵啟動 App

### 1. Web 版啟動方式
- 需求：macOS 內建 Python 3（無第三方套件相依）。
- 手動啟動：於專案根目錄執行 `python3 web/server.py`，瀏覽器開啟 `http://localhost:8080`。
- AI 功能設定：設定讀取優先序為「環境變數 > `web/ai_config.json` > `include/config.h`」，範本請參考 `web/ai_config.example.json`。

### 2. 一鍵啟動 App（`SmartLedger.app`）
- 專案根目錄附 `SmartLedger.app`，於 Finder **雙擊即可啟動**：自動檢查 Python 3、啟動本地伺服器、開啟瀏覽器。
- 若伺服器已在運行，會跳出對話框可選擇「在瀏覽器開啟」或「結束程式」。
- 執行期產生的 `.server.log`（伺服器日誌）與 `.server.pid`（行程代碼）已加入 `.gitignore`，不會進版控。
- App 圖示由 `tools/make_icon.py` 產生（純 Python，無第三方套件），重新產生方式：`python3 tools/make_icon.py`。
