# SmartLedger-C 組員分工與開發任務說明

> 更新日期：2026-12-15  
> 適用對象：SmartLedger-C 三人小組（組長 + 兩位組員）  
> 依據：`AGENTS.md` 專案規格與 Git 協作紅線

---

## 一、目前狀態

- `main` 已同步至 merge 後的 commit：`c10b754`
- 已從最新 `main` 建立並推送 4 個開發分支：
  - `feat/core-ledger`
  - `feat/json-parser`
  - `feat/ai-bridge`
  - `feat/ui-report`
- 目前程式碼為**可編譯骨架**：選單可執行，但 CRUD／排序／CSV／AI／報表均為 stub。

---

## 二、分支與負責人總表

| 分支 | 負責人 | 允許修改的檔案 | 前置依賴 |
|---|---|---|---|
| `feat/core-ledger` | 組員 A（核心與檔案）| `include/ledger.h`、`src/ledger.c` | 無 |
| `feat/json-parser` | 組員 B（AI 串接）| `include/cJSON.h`、`src/cJSON.c` | 無，先做 |
| `feat/ai-bridge` | 組員 B（AI 串接）| `include/ai_bridge.h`、`src/ai_bridge.c`、`Makefile` | 先完成 `feat/json-parser` |
| `feat/ui-report` | 組員 C（UI／報表）| `include/ui.h`、`src/ui.c` | 無 |

> 此處先假定**組長**認領**組員 A（核心與檔案）**。若組長想做 AI 或 UI，跟其他組員對調即可，分支可用原本的不用改。

**遠端分支**

- https://github.com/61490013m-jpg/SmartLedger-C/tree/feat/core-ledger
- https://github.com/61490013m-jpg/SmartLedger-C/tree/feat/json-parser
- https://github.com/61490013m-jpg/SmartLedger-C/tree/feat/ai-bridge
- https://github.com/61490013m-jpg/SmartLedger-C/tree/feat/ui-report

---

## 三、組員 A：核心帳務與檔案系統

**分支**：`feat/core-ledger`  
**檔案**：`include/ledger.h`、`src/ledger.c`

### 要做的事

1. 補完以下函式：
   - `ledger_update_by_id`：依 ID 修改紀錄
   - `ledger_delete_by_id`：依 ID 刪除紀錄
   - `ledger_find_by_id`：依 ID 查詢，回傳指標
   - `ledger_search`：關鍵字查詢，結果寫入 `out`
2. 補完排序（使用 `qsort`）：
   - `ledger_sort_by_amount`：依金額排序
   - `ledger_sort_by_date`：依日期排序
   - 兩者都要支援升冪／降冪（`descending` 參數）
3. 補完 CSV 讀寫：
   - `ledger_load_csv`：讀取 `data/records.csv`
   - `ledger_save_csv`：寫入 `data/records.csv`
   - UTF-8 編碼、相容 Excel
   - 欄位順序：`id,date,type,category,amount,note`
   - 備註含逗號、引號或換行時要正確跳脫
4. 保持 `ledger_init` / `ledger_free` / `ledger_add` 現有行為；程式結束前必須完整 `free`，不可洩漏。

### 不要修改

`main.c`、`ui.c`、`ai_bridge.c`、`cJSON.c`、`Makefile`

### 驗收條件

- `make clean && make`：0 error、無嚴重 warning
- 自寫測試：新增 → 修改 → 刪除 → 查詢 → 排序 → 存 CSV → 再讀回，結果一致
- AddressSanitizer 檢查無越界／崩潰
- Commit 訊息：`feat: 完成帳目 CRUD 與 CSV 讀寫`
- PR 標題：`[Feature] 完成核心帳務與檔案讀寫`

---

## 四、組員 B：本地 AI 串接

組員 B 有**兩個分支，請先做 `feat/json-parser`，再做 `feat/ai-bridge`**。

### 4.1 `feat/json-parser`（先做）

**檔案**：`include/cJSON.h`、`src/cJSON.c`

**要做的事**

1. 擴充目前自建輕量 cJSON：
   - 支援陣列解析
   - 新增 `cJSON_GetArraySize` / `cJSON_GetArrayItem`（若需要）
   - 補基本 `\uXXXX` 跳脫
   - 強化錯誤處理：格式錯誤時回 `NULL`，不可崩潰
2. 現有物件／字串／數字／`true`／`false`／`null` 功能不可破壞。

**驗收條件**

- ASan 測試：巢狀物件、陣列、跳脫字元、錯誤 JSON
- Commit：`feat: 擴充 cJSON 陣列解析與錯誤處理`

### 4.2 `feat/ai-bridge`（接著做）

**檔案**：`include/ai_bridge.h`、`src/ai_bridge.c`、`Makefile`

**要做的事**

1. 用 `libcurl` 發送 HTTP POST 到 `AI_API_BASE_URL`（端點讀自 `config.h`），`Makefile` 加上 `-lcurl`。
2. **自然語言記帳**：組 prompt，要求模型回純 JSON（`date`、`type`、`category`、`amount`、`note`），用 cJSON 解析後填入 `ParsedRecord`。
3. **AI 財務健檢**：彙整各分類消費金額，請求模型產出約 150 字繁體中文分析，寫入 `out`。
4. **離線安全機制**：
   - Timeout 設 5 秒
   - 連線失敗或回傳異常時印出提示、回傳 `-1`，退回手動輸入
   - 嚴禁 segfault
5. 若需 API Key，在 `config.example.h` 放範本設定；真 key 放本機 `config.h`，**不要提交**（`.gitignore` 已忽略）。

**不要修改**

`ledger.c`、`ui.c`、`main.c`

**驗收條件**

- `make clean && make`（含 `-lcurl`）0 error、無嚴重 warning
- 無本地模型時，5 秒內觸發 fallback，程式存活且有提示
- Commit：`feat: 串接本地 AI 與離線 fallback`
- PR 標題：`[Feature] 串接本地 AI 模型與離線備援`

---

## 五、組員 C：終端機介面與報表

**分支**：`feat/ui-report`  
**檔案**：`include/ui.h`、`src/ui.c`

### 要做的事

1. 保留現有安全輸入（`fgets` + `strtol` / `strtod`），補強：
   - 輸入緩衝區滿的處理
   - 尾端垃圾字元防呆
   - **不可直接使用裸 `scanf`**
2. 完成 `ui_print_records`：表頭、欄位對齊、收支類型顯示。
3. 完成 `ui_print_category_chart`：
   - 依分類支出百分比畫 ASCII 長條圖
   - 使用傳入的 `budget` 判斷超支
   - ANSI 顏色：80% 黃字、100% 紅字
4. `ui_print_advice` 可加排版，但不要改函式簽章。

### 不要修改

`ledger.c`、`ai_bridge.c`、`cJSON.c`、`main.c`

### 驗收條件

- `make clean && make`：0 error、無嚴重 warning
- 目視檢查長條圖與顏色
- PR 內必須標註 **`視覺變更`**
- Commit：`feat: 完成終端機報表與預算警告`
- PR 標題：`[Feature] 完成終端機報表與預算超支警告`

---

## 六、共同開發流程（每個人都要做）

```bash
git fetch --all
git checkout feat/core-ledger      # 依自己負責的分支替換
# 若本機沒有該分支：
# git checkout -b feat/core-ledger origin/feat/core-ledger
```

1. **只改自己分支、只改自己負責的檔案**。
2. 不要直接在 `main` 開發、commit 或本地 `git merge`。
3. 若 `main` 有更新：`git fetch` 後用 `git rebase origin/main`，或告知組長處理。
4. Commit 前 Gate Check（全部通過才能 commit）：
   - [ ] `make clean && make`：0 error、無嚴重 warning
   - [ ] 對應模組測試／邊界測試通過
   - [ ] `git status`、`git diff` 無 `*.o`、`smartledger`、`data/records.csv`、`include/config.h`
5. Commit 訊息：
   - 繁體中文
   - 格式：`Type: 簡短描述`（例如 `feat: 新增帳目功能`），≤ 50 字
   - Type 僅限：`feat`、`chore`、`refactor`、`docs`、`fix`
6. 完成後：
   ```bash
   git push -u origin HEAD
   ```
   開 PR，貼下方的內文模板，標註特殊變更，然後停下來等人類審查合併。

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
- 模組／API：列出受影響函式或資料結構。

【測試方法】
- `make clean && make`：結果。
- 測試指令與結果。
- `git status` / `git diff`：無殘留執行檔與機密資訊。

`視覺變更`（若有終端機畫面、排版或顏色改動才填）
- 說明改了什麼畫面／顏色。

`效能影響`（若有記憶體配置或演算法效率改動才填）
- 說明影響。
````

**PR 標題格式**：`[Type] 繁體中文簡短標題`  
Type 僅限：`[Feature]`、`[Fix]`、`[refactor]`、`[docs]`、`[test]`

---

## 八、重要提醒

- `include/config.h` 是機密設定，已列入 `.gitignore`，**絕對不要 commit**。
- `data/records.csv` 是個人測試資料，也不要 commit；範例用 `data/sample.csv`。
- 三人不要同時改同一個檔案；若要跨模組整合，先開 PR 合併後再由組長統一處理 `main.c` 串接。
- 任何 commit 前都要跑 Gate Check；未通過不要 commit 或開 PR。
- 開完 PR 後停止寫入，等待組員人工審查與合併。
