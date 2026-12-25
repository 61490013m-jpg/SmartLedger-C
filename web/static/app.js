/* ===== SmartLedger-C Web 前端邏輯 ===== */

const API_BASE = "/api";

// 分類顏色（對應 Chart.js，Apple 系統色）
const CATEGORY_COLORS = {
    "飲食": "#ff3b30",
    "交通": "#007aff",
    "娛樂": "#af52de",
    "居住": "#ff9500",
    "醫療": "#00c7be",
    "購物": "#ff2d55",
    "薪資": "#34c759",
    "其他": "#8e8e93",
};

// 自訂分類的延伸調色板：預設 8 色以外的分類以此分配，避免全部落入同一灰色難辨識
const CATEGORY_EXTRA_COLORS = [
    "#5ac8fa", "#ffcc00", "#ff9f0a", "#30d158",
    "#66d4cf", "#0a84ff", "#c644fc", "#ff6482",
    "#a2845e", "#7b68ee", "#2ecc71", "#e84393",
];

// 取得分類顏色：預設分類用固定色；自訂分類以名稱雜湊自延伸調色板取色（同名同色、跨渲染穩定）
function categoryColor(name) {
    if (CATEGORY_COLORS[name]) return CATEGORY_COLORS[name];
    let hash = 0;
    for (const ch of String(name)) hash = (hash * 31 + ch.codePointAt(0)) >>> 0;
    return CATEGORY_EXTRA_COLORS[hash % CATEGORY_EXTRA_COLORS.length];
}

// ===== 深色／淺色模式 =====
// 主題狀態由 <head> 內聯腳本先行套用（避免閃白），這裡負責切換與持久化
function isDarkTheme() {
    return document.documentElement.getAttribute("data-theme") === "dark";
}

function applyTheme(dark, persist) {
    document.documentElement.setAttribute("data-theme", dark ? "dark" : "light");
    if (persist) localStorage.setItem("theme", dark ? "dark" : "light");
    // 同步瀏覽器／PWA 狀態列顏色
    const meta = document.querySelector('meta[name="theme-color"]');
    if (meta) meta.content = dark ? "#000000" : "#0a84ff";
    // 更新切換按鈕（圖示＋文字，明示目前模式）
    const btn = document.getElementById("btn-theme-toggle");
    if (btn) btn.textContent = dark ? "🌙 深色模式" : "☀️ 淺色模式";
}

function toggleTheme() {
    const dark = !isDarkTheme();
    applyTheme(dark, true);
    // 圖表圖例文字顏色需跟隨主題，重新渲染
    if (latestStats) renderChart();
}

// 圖例文字顏色：深色模式用淺灰，淺色模式用中灰
function chartLegendColor() {
    return isDarkTheme() ? "#98989f" : "#6e6e73";
}

// 預設分類（與 C 版 k_default_categories 一致，供重設使用）
const DEFAULT_CATEGORIES = ["飲食", "交通", "娛樂", "居住", "醫療", "購物", "薪資", "其他"];

// 預設分類的預設圖示（與後端 DEFAULT_CATEGORY_ICONS 一致，作為 fallback）
const DEFAULT_CATEGORY_ICONS = {
    "飲食": "🍜", "交通": "🚌", "娛樂": "🎮", "居住": "🏠",
    "醫療": "💊", "購物": "🛍️", "薪資": "💰", "其他": "📌",
};

// 新增／更換分類圖示用的 emoji 選板
const CATEGORY_ICON_PALETTE = [
    "🍜", "☕", "🍱", "🚌", "🚗", "✈️", "🎮", "🎬", "🏠", "💊",
    "🛍️", "💰", "📈", "📚", "🐶", "👕", "🎁", "🏦", "🎵", "⚽", "📌",
];

let allRecords = [];
let categories = [];
// 批次刪除：目前勾選選取中的帳目 ID（renderTable 會依可視列表修剪）
let selectedIds = new Set();
let categoryIcons = {};     // 分類名 → emoji（後端已合併預設與自訂）
let selectedNewIcon = "";   // 新增分類表單目前選中的圖示
let chartInstance = null;
let autoRefreshTimer = null;
let currentUser = null;     // 登入使用者 { username, name }

// 時間區間篩選：摘要卡片、圖表與帳目列表只統計／顯示選定範圍（預設本月）
let rangeFilter = { mode: "month", start: "", end: "" };
// 分類排除：圖表佔比計算時跳過這些分類（例如排除學費只看其他）
let excludedCats = new Set();
// 最新一次的統計資料（供分類排除重繪圖表時重用）
let latestStats = null;
// 預算警示折算 TWD 用的匯率（與幣別換算共用 currencyRates，另行快取）
let statsRatesLoaded = false;

// 需求⑥：帳目照片（Modal 內暫存）
// photoDataUri：新選／新拍的 data URI（null＝沒選）
// photoRemoved：編輯既有帳目時按「移除照片」（儲存時送 photo:"" 清伺服器檔）
// existingPhoto：編輯中的帳目既有照片檔名（空字串＝無照片）
let photoDataUri = null;
let photoRemoved = false;
let existingPhoto = "";

// ----------------------------------------------------------------------
// 初始化
// ----------------------------------------------------------------------

document.addEventListener("DOMContentLoaded", async () => {
    // 登入狀態檢查（伺服器已過濾未登入請求，這裡處理 session 過期與使用者顯示）
    const authed = await checkAuth();
    if (!authed) return;   // 已導向登入頁，中止初始化

    refreshAll();
    ensureStatsRates();   // 載入匯率供預算警示折算 TWD（失敗不影響其他功能）

    // 綁定事件：帳目
    document.getElementById("btn-add").addEventListener("click", () => openModal());
    document.getElementById("btn-modal-close").addEventListener("click", closeModal);
    document.getElementById("btn-cancel").addEventListener("click", closeModal);
    document.getElementById("record-form").addEventListener("submit", handleSubmit);
    document.getElementById("search-input").addEventListener("input", renderTable);
    document.getElementById("budget-input").addEventListener("input", updateBudgetWarning);

    // 綁定事件：批次刪除（全選＋勾選＋刪除選取）
    document.getElementById("btn-batch-delete").addEventListener("click", bulkDeleteRecords);
    document.getElementById("check-all").addEventListener("change", (e) => {
        if (e.target.checked) {
            getVisibleRecords().forEach(r => selectedIds.add(r.id));
        } else {
            selectedIds.clear();
        }
        renderTable();
    });
    // 表格內勾選框用事件委派處理（列會隨過濾重繪，不能逐列綁定）
    document.getElementById("records-body").addEventListener("change", (e) => {
        if (!e.target.classList.contains("record-check")) return;
        const id = parseInt(e.target.dataset.id, 10);
        if (e.target.checked) selectedIds.add(id);
        else selectedIds.delete(id);
        updateBulkBar();
    });

    // 綁定事件：需求⑥ 帳目照片（拍照／上傳／移除）
    document.getElementById("btn-photo-camera").addEventListener("click", () => {
        document.getElementById("form-photo-camera").click();
    });
    document.getElementById("btn-photo-upload").addEventListener("click", () => {
        document.getElementById("form-photo-upload").click();
    });
    document.getElementById("form-photo-camera").addEventListener("change", handlePhotoFile);
    document.getElementById("form-photo-upload").addEventListener("change", handlePhotoFile);
    document.getElementById("btn-photo-remove").addEventListener("click", removePhoto);

    // 綁定事件：時間區間篩選（摘要＋圖表＋列表）
    document.getElementById("range-select").addEventListener("change", handleRangeChange);
    document.getElementById("range-start").addEventListener("change", handleRangeChange);
    document.getElementById("range-end").addEventListener("change", handleRangeChange);

    // 綁定事件：分頁
    document.getElementById("tabs").addEventListener("click", (e) => {
        const btn = e.target.closest(".tab");
        if (btn) switchTab(btn.dataset.tab);
    });

    // 綁定事件：分類管理
    document.getElementById("category-form").addEventListener("submit", handleAddCategory);
    document.getElementById("btn-reset-categories").addEventListener("click", handleResetCategories);

    // 綁定事件：報表
    document.getElementById("btn-export-report").addEventListener("click", exportReport);

    // 綁定事件：F2 CSV 匯出匯入
    document.getElementById("btn-export-csv").addEventListener("click", exportCsv);
    document.getElementById("btn-import-pick").addEventListener("click", () => {
        document.getElementById("import-file").click();
    });
    document.getElementById("import-file").addEventListener("change", handleImportFile);

    // 綁定事件：AI 財務健檢
    document.getElementById("btn-ai-advice").addEventListener("click", handleAiAdvice);

    // 綁定事件：AI 智能問答（按鈕或 Enter 送出）
    document.getElementById("btn-ai-query").addEventListener("click", handleAiQuery);
    document.getElementById("ai-query-input").addEventListener("keydown", (e) => {
        if (e.key === "Enter") {
            e.preventDefault();
            handleAiQuery();
        }
    });

    // 綁定事件：AI 智能記帳（多行輸入以 Enter 換行，點按鈕解析）
    document.getElementById("btn-ai-parse").addEventListener("click", handleAiParse);

    // 綁定事件：需求⑤ 自備 AI 設定
    document.getElementById("btn-ai-settings").addEventListener("click", openAiSettings);
    document.getElementById("btn-ai-settings-close").addEventListener("click", () => {
        document.getElementById("ai-settings-modal").style.display = "none";
    });
    document.getElementById("ai-settings-form").addEventListener("submit", saveAiSettings);
    document.getElementById("btn-ai-settings-test").addEventListener("click", testAiSettings);
    document.getElementById("btn-ai-settings-clear").addEventListener("click", clearAiSettings);

    // 綁定事件：幣別換算
    document.getElementById("currency-form").addEventListener("submit", handleCurrencyConvert);
    document.getElementById("btn-currency-swap").addEventListener("click", swapCurrencies);
    document.getElementById("btn-rates-refresh").addEventListener("click", () => loadRates(true));

    // 綁定事件：決策轉盤
    document.getElementById("btn-wheel-spin").addEventListener("click", handleWheelSpin);
    document.getElementById("wheel-form").addEventListener("submit", handleWheelAdd);
    document.getElementById("btn-wheel-reset").addEventListener("click", handleWheelReset);

    // 綁定事件：自動更新
    document.getElementById("btn-auto-refresh").addEventListener("click", toggleAutoRefresh);
    document.getElementById("btn-refresh-now").addEventListener("click", refreshAll);

    // 綁定事件：深色／淺色模式切換（初始圖示依目前主題）
    applyTheme(isDarkTheme(), false);
    document.getElementById("btn-theme-toggle").addEventListener("click", toggleTheme);
    // 使用者未手動選擇時，跟隨系統主題變化
    window.matchMedia("(prefers-color-scheme: dark)").addEventListener("change", (e) => {
        if (!localStorage.getItem("theme")) applyTheme(e.matches, false);
    });

    // 綁定事件：登出
    document.getElementById("btn-logout").addEventListener("click", handleLogout);

    // 綁定事件：分帳（群組、支出 Modal）
    document.getElementById("btn-create-group").addEventListener("click", openGroupModal);
    document.getElementById("btn-group-close").addEventListener("click", closeGroupModal);
    document.getElementById("btn-group-cancel").addEventListener("click", closeGroupModal);
    document.getElementById("group-form").addEventListener("submit", handleCreateGroup);
    document.getElementById("btn-detail-back").addEventListener("click", showGroupList);
    document.getElementById("btn-detail-rename").addEventListener("click", () => {
        if (currentGroupId) openGroupEdit(currentGroupId, currentGroupDetail?.name);
    });
    document.getElementById("btn-detail-delete").addEventListener("click", () => {
        if (currentGroupId) handleDeleteGroup(currentGroupId);
    });
    document.getElementById("btn-add-expense").addEventListener("click", openExpenseModal);
    document.getElementById("btn-expense-close").addEventListener("click", closeExpenseModal);
    document.getElementById("btn-expense-cancel").addEventListener("click", closeExpenseModal);
    document.getElementById("expense-form").addEventListener("submit", handleAddExpense);
    document.getElementById("btn-split-ai-parse").addEventListener("click", handleSplitAiParse);
    document.getElementById("btn-split-all").addEventListener("click", () => setSplitChecks(true));
    document.getElementById("btn-split-none").addEventListener("click", () => setSplitChecks(false));
    document.getElementById("btn-copy-link").addEventListener("click", copyShareLink);
    document.getElementById("group-modal").addEventListener("click", (e) => {
        if (e.target.id === "group-modal") closeGroupModal();
    });
    // 需求②：群組卡片上的改名／刪除按鈕（事件委派）
    document.getElementById("group-list").addEventListener("click", (e) => {
        const btn = e.target.closest("button[data-action]");
        if (!btn) return;
        e.stopPropagation();   // 避免觸發卡片的 openGroup
        const gid = Number(btn.dataset.gid);
        if (btn.dataset.action === "edit") {
            openGroupEdit(gid, btn.dataset.name);
        } else if (btn.dataset.action === "delete") {
            handleDeleteGroup(gid);
        }
    });
    document.getElementById("btn-group-edit-close").addEventListener("click", closeGroupEditModal);
    document.getElementById("btn-group-edit-cancel").addEventListener("click", closeGroupEditModal);
    document.getElementById("group-edit-form").addEventListener("submit", handleGroupRename);
    document.getElementById("group-edit-modal").addEventListener("click", (e) => {
        if (e.target.id === "group-edit-modal") closeGroupEditModal();
    });
    document.getElementById("expense-modal").addEventListener("click", (e) => {
        if (e.target.id === "expense-modal") closeExpenseModal();
    });

    // 點擊 modal 外部關閉
    document.getElementById("record-modal").addEventListener("click", (e) => {
        if (e.target.id === "record-modal") closeModal();
    });

    // 支援 URL hash 直達分頁（例：/#split、/#split/<群組id>）
    const rawHash = location.hash.replace("#", "");
    if (rawHash) {
        const [tabName] = rawHash.split("/");
        if (document.querySelector(`.tab[data-tab="${tabName}"]`)) {
            switchTab(tabName);
        }
    }
});

// ----------------------------------------------------------------------
// 登入狀態
// ----------------------------------------------------------------------

// 檢查 session：合法回傳 true 並顯示使用者；否則導向登入頁回傳 false
async function checkAuth() {
    try {
        const res = await fetch(`${API_BASE}/me`);
        if (res.status === 401) {
            location.href = "/login?next=" + encodeURIComponent(location.pathname);
            return false;
        }
        const data = await res.json();
        if (!data.ok) throw new Error(data.error || "未登入");
        currentUser = data.user;
        document.getElementById("user-chip").textContent =
            "👤 " + currentUser.name + "（" + currentUser.username + "）";
        return true;
    } catch (err) {
        console.error("登入狀態檢查失敗：", err);
        location.href = "/login?next=" + encodeURIComponent(location.pathname);
        return false;
    }
}

async function handleLogout() {
    try {
        await fetch(`${API_BASE}/logout`, { method: "POST" });
    } catch (err) {
        console.error("登出請求失敗：", err);
    }
    location.href = "/login";
}

// ----------------------------------------------------------------------
// 分頁切換
// ----------------------------------------------------------------------

function switchTab(name) {
    document.querySelectorAll(".tab").forEach(t =>
        t.classList.toggle("active", t.dataset.tab === name));
    document.querySelectorAll(".tab-page").forEach(p => {
        p.style.display = (p.id === "page-" + name) ? "block" : "none";
    });

    // 切到各分頁時重新載入資料，確保與 C 版或其他分頁的變更同步
    if (name === "monthly") loadMonthly();
    if (name === "categories") loadCategories();
    if (name === "currency") loadRates(false);
    if (name === "wheel") loadWheel();
    if (name === "split") {
        // #split/<群組id>：直接開啟該群組詳情
        const sub = location.hash.split("/")[1];
        if (sub && /^\d+$/.test(sub)) {
            openGroup(parseInt(sub, 10));
        } else {
            loadSplitGroups();
        }
    }
}

// ----------------------------------------------------------------------
// 時間區間篩選＋幣別折算輔助
// ----------------------------------------------------------------------

// 本地日期格式化為 YYYY-MM-DD（避免 toISOString 的 UTC 時區誤差）
function fmtDate(d) {
    const y = d.getFullYear();
    const m = String(d.getMonth() + 1).padStart(2, "0");
    const day = String(d.getDate()).padStart(2, "0");
    return `${y}-${m}-${day}`;
}

// 依目前選定的區間模式回傳 { start, end }（皆為 YYYY-MM-DD 或空字串）
function getRangeStartEnd() {
    const mode = rangeFilter.mode;
    if (mode === "custom") {
        return { start: rangeFilter.start || "", end: rangeFilter.end || "" };
    }
    const now = new Date();
    if (mode === "month") {
        return { start: fmtDate(new Date(now.getFullYear(), now.getMonth(), 1)), end: fmtDate(now) };
    }
    if (mode === "week") {
        // 本週一為起點：getDay() 0=週日，往回推至週一
        const start = new Date(now);
        const daysSinceMonday = (now.getDay() + 6) % 7;
        start.setDate(now.getDate() - daysSinceMonday);
        return { start: fmtDate(start), end: fmtDate(now) };
    }
    return { start: "", end: "" };
}

// 帳目列表／預算警示用的過濾後帳目（依目前區間）
function filteredRecords() {
    const { start, end } = getRangeStartEnd();
    if (!start && !end) return allRecords;
    return allRecords.filter(r => {
        if (start && r.date < start) return false;
        if (end && r.date > end) return false;
        return true;
    });
}

// silent 載入匯率供預算警示折算（不更新幣別換算分頁 UI）
async function ensureStatsRates() {
    if (statsRatesLoaded && currencyRates) return;
    try {
        const res = await fetch(`${API_BASE}/rates`);
        const data = await res.json();
        if (data.ok && data.rates) {
            currencyRates = data.rates;
            statsRatesLoaded = true;
            renderTable();   // 需求①：匯率到手後重繪明細的 TWD 折算顯示
        }
    } catch (e) { /* 靜默失敗：退回不折算 */ }
}

// 將某幣別金額折算為 TWD（無匯率表或不明幣別時原值返回）
function toTwd(amount, currency) {
    if (!currencyRates || !currency || currency === "TWD") return amount;
    const rateCur = currencyRates[currency];
    const rateTwd = currencyRates["TWD"];
    if (!rateCur || !rateTwd) return amount;
    return amount * rateTwd / rateCur;
}

// 區間選單／自訂起訖改變：重算列表與統計
function handleRangeChange() {
    const mode = document.getElementById("range-select").value;
    rangeFilter.mode = mode;
    const custom = document.getElementById("range-custom");
    if (mode === "custom") {
        custom.style.display = "inline";
        rangeFilter.start = document.getElementById("range-start").value;
        rangeFilter.end = document.getElementById("range-end").value;
    } else {
        custom.style.display = "none";
        rangeFilter.start = "";
        rangeFilter.end = "";
    }
    renderTable();
    loadStats();
}

// ----------------------------------------------------------------------
// API 呼叫
// ----------------------------------------------------------------------

async function refreshAll() {
    await Promise.allSettled([
        loadRecords(),
        loadStats(),
        loadCategories(),
        refreshAiSettings(),
    ]);
    setRefreshStatus();
}

async function loadRecords() {
    try {
        const res = await fetch(`${API_BASE}/records`);
        allRecords = await res.json();
        renderTable();
    } catch (err) {
        console.error("載入帳目失敗：", err);
    }
}

async function loadStats() {
    // 依目前選定區間向後端取統計（後端已折算 TWD）
    const { start, end } = getRangeStartEnd();
    let url = `${API_BASE}/stats`;
    const params = [];
    if (start) params.push("start=" + encodeURIComponent(start));
    if (end) params.push("end=" + encodeURIComponent(end));
    if (params.length) url += "?" + params.join("&");

    try {
        const res = await fetch(url);
        const stats = await res.json();
        latestStats = stats;
        updateDashboard(stats);
        renderCategoryFilter();
        renderChart();
        updateBudgetWarning();
    } catch (err) {
        console.error("載入統計失敗：", err);
    }
}

async function loadMonthly() {
    try {
        const res = await fetch(`${API_BASE}/monthly`);
        renderMonthly(await res.json());
    } catch (err) {
        console.error("載入月度統計失敗：", err);
    }
}

async function loadCategories() {
    try {
        const [res, iconRes] = await Promise.all([
            fetch(`${API_BASE}/categories`),
            fetch(`${API_BASE}/category_icons`),
        ]);
        categories = await res.json();
        categoryIcons = (await iconRes.json()).icons || {};
        renderCategoryOptions();
        renderCategoryList();
        renderIconPicker();
    } catch (err) {
        console.error("載入分類失敗：", err);
    }
}

// 分類的顯示圖示（無自訂時退回預設圖示，仍無則空字串）
function categoryIcon(name) {
    return categoryIcons[name] || DEFAULT_CATEGORY_ICONS[name] || "";
}

// 重新向伺服器取得最新圖示對照（新增／刪除／重設分類後同步用）
async function refreshIcons() {
    try {
        const res = await fetch(`${API_BASE}/category_icons`);
        categoryIcons = (await res.json()).icons || {};
        renderCategoryOptions();
        renderCategoryList();
    } catch (err) {
        console.error("載入圖示失敗：", err);
    }
}

// 「圖示＋名稱」的完整標籤（無圖示時只有名稱）
function categoryLabel(name) {
    const icon = categoryIcon(name);
    return icon ? icon + " " + name : name;
}

async function saveRecord(record, id) {
    const url = id ? `${API_BASE}/records/${id}` : `${API_BASE}/records`;
    const method = id ? "PUT" : "POST";

    try {
        const res = await fetch(url, {
            method: method,
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify(record),
        });
        if (res.ok) {
            await loadRecords();
            await loadStats();
            closeModal();
        } else {
            alert("儲存失敗，請確認輸入格式。");
        }
    } catch (err) {
        console.error("儲存失敗：", err);
        alert("儲存失敗，請確認伺服器是否運行中。");
    }
}

async function deleteRecord(id) {
    if (!confirm("確定要刪除這筆帳目？")) return;

    try {
        const res = await fetch(`${API_BASE}/records/${id}`, { method: "DELETE" });
        if (res.ok) {
            await loadRecords();
            await loadStats();
        } else {
            alert("刪除失敗。");
        }
    } catch (err) {
        console.error("刪除失敗：", err);
    }
}

// ----------------------------------------------------------------------
// 自動更新
// ----------------------------------------------------------------------

function toggleAutoRefresh() {
    const btn = document.getElementById("btn-auto-refresh");
    if (autoRefreshTimer) {
        clearInterval(autoRefreshTimer);
        autoRefreshTimer = null;
        btn.textContent = "開啟自動更新";
    } else {
        // 每 5 秒重新整理，可即時看到 C 版終端機新增的帳目
        autoRefreshTimer = setInterval(refreshAll, 5000);
        btn.textContent = "關閉自動更新";
    }
    setRefreshStatus();
}

function setRefreshStatus() {
    const el = document.getElementById("refresh-status");
    const now = new Date().toLocaleTimeString("zh-TW");
    el.textContent = autoRefreshTimer
        ? `自動更新：每 5 秒（最後更新 ${now}）`
        : `自動更新：關閉（最後更新 ${now}）`;
}

// ----------------------------------------------------------------------
// 渲染：帳目列表
// ----------------------------------------------------------------------

// 套用時間區間＋關鍵字過濾與排序（總覽表格與「全選」共用同一結果）
function getVisibleRecords() {
    const keyword = document.getElementById("search-input").value.trim().toLowerCase();

    // 先依時間區間過濾，再套用關鍵字搜尋
    let filtered = filteredRecords();
    if (keyword) {
        filtered = filtered.filter(r =>
            r.category.toLowerCase().includes(keyword) ||
            r.note.toLowerCase().includes(keyword) ||
            (r.payment || "").toLowerCase().includes(keyword) ||
            (r.currency || "TWD").toLowerCase().includes(keyword) ||
            r.date.includes(keyword)
        );
    }

    // 排序：日期新的在最上面；同日期以 ID（較新建立的）優先
    return [...filtered].sort((a, b) =>
        b.date.localeCompare(a.date) || b.id - a.id
    );
}

function renderTable() {
    const filtered = getVisibleRecords();
    const tbody = document.getElementById("records-body");
    const emptyState = document.getElementById("empty-state");

    if (filtered.length === 0) {
        tbody.innerHTML = "";
        emptyState.style.display = "block";
        selectedIds.clear();   // 列表空時沒有可勾取的項目
        updateBulkBar();
        return;
    }
    emptyState.style.display = "none";

    // 批次選取修剪：只保留仍存在于目前列表的勾選（避免過濾後誤刪）
    const visibleIds = new Set(filtered.map(r => r.id));
    for (const id of [...selectedIds]) {
        if (!visibleIds.has(id)) selectedIds.delete(id);
    }

    tbody.innerHTML = filtered.map(r => {
        const cur = r.currency || "TWD";
        // TWD 顯示 NT$，其他幣別以代碼為前綴
        const prefix = cur === "TWD" ? "NT$ " : cur + " ";
        // 需求①：非 TWD 幣別同時顯示折算 TWD（≈ NT$ xxx）
        const twdLine = cur !== "TWD" && currencyRates
            ? `<div class="amount-twd">≈ NT$ ${toTwd(r.amount, cur).toLocaleString('zh-TW', {minimumFractionDigits: 2})}</div>`
            : "";
        return `
        <tr>
            <td class="col-check"><input type="checkbox" class="record-check" data-id="${r.id}" aria-label="選取這筆帳目"${selectedIds.has(r.id) ? " checked" : ""}></td>
            <td>${r.date}</td>
            <td class="${r.type === 1 ? 'type-income' : 'type-expense'}">
                ${r.type === 1 ? '收入' : '支出'}
            </td>
            <td>${escapeHtml(categoryLabel(r.category))}</td>
            <td class="amount-cell ${r.type === 1 ? 'type-income' : 'type-expense'}">
                ${r.type === 1 ? '+' : '-'}${prefix}${r.amount.toLocaleString('zh-TW', {minimumFractionDigits: 2})}
                ${twdLine}
            </td>
            <td>${escapeHtml(r.payment || "現金")}</td>
            <td>${escapeHtml(cur)}</td>
            <td class="cell-note" title="${escapeHtml(r.note)}">${escapeHtml(r.note)}</td>
            <td>${r.photo
                ? `<a href="/photos/${encodeURIComponent(r.photo)}" target="_blank" rel="noopener">`
                  + `<img class="record-thumb" src="/photos/${encodeURIComponent(r.photo)}" alt="帳目照片">`
                  + `</a>`
                : ""}</td>
            <td>
                <button class="btn btn-sm btn-edit" onclick="editRecord(${r.id})">編輯</button>
                <button class="btn btn-sm btn-delete" onclick="deleteRecord(${r.id})">刪除</button>
            </td>
        </tr>
    `;
    }).join("");

    updateBulkBar();
}

// 同步「全選」核取框與「刪除選取」按鈕狀態
function updateBulkBar() {
    const btn = document.getElementById("btn-batch-delete");
    const checkAll = document.getElementById("check-all");
    const n = selectedIds.size;
    btn.style.display = n > 0 ? "inline-block" : "none";
    btn.textContent = `刪除選取（${n}）`;

    const visible = getVisibleRecords();
    const visibleSelected = visible.filter(r => selectedIds.has(r.id)).length;
    checkAll.checked = visible.length > 0 && visibleSelected === visible.length;
    checkAll.indeterminate = visibleSelected > 0 && visibleSelected < visible.length;
}

// 批次刪除：一次刪除所有勾選的帳目
async function bulkDeleteRecords() {
    if (!selectedIds.size) return;
    const n = selectedIds.size;
    if (!confirm(`確定要刪除選取的 ${n} 筆帳目？此操作無法復原。`)) return;

    try {
        const res = await fetch(`${API_BASE}/records`, {
            method: "DELETE",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ ids: [...selectedIds] }),
        });
        const data = await res.json().catch(() => null);
        if (res.ok) {
            selectedIds.clear();
            await loadRecords();
            await loadStats();
        } else {
            alert((data && data.error) || "批次刪除失敗。");
        }
    } catch (err) {
        console.error("批次刪除失敗：", err);
        alert("批次刪除失敗，請確認伺服器是否運行中。");
    }
}

function updateDashboard(stats) {
    document.getElementById("total-income").textContent =
        `NT$ ${stats.total_income.toLocaleString('zh-TW', {minimumFractionDigits: 2})}`;
    document.getElementById("total-expense").textContent =
        `NT$ ${stats.total_expense.toLocaleString('zh-TW', {minimumFractionDigits: 2})}`;
    document.getElementById("balance").textContent =
        `NT$ ${stats.balance.toLocaleString('zh-TW', {minimumFractionDigits: 2})}`;
    document.getElementById("record-count").textContent = stats.count;
}

function renderChart() {
    if (!latestStats) return;
    const ctx = document.getElementById("category-chart").getContext("2d");

    if (chartInstance) {
        chartInstance.destroy();
    }

    // 排除已勾選的分類，佔比只重算剩下的分類
    const items = latestStats.by_category.filter(c => !excludedCats.has(c.category));
    const cats = items.map(c => c.category);
    const amounts = items.map(c => c.amount);
    // 自訂分類指派不重複的延伸調色板顏色，避免多塊同色難辨識
    const usedColors = new Set(cats.map(c => CATEGORY_COLORS[c]).filter(Boolean));
    let extraIdx = 0;
    const nextExtraColor = () => {
        while (usedColors.has(CATEGORY_EXTRA_COLORS[extraIdx % CATEGORY_EXTRA_COLORS.length])) extraIdx++;
        const col = CATEGORY_EXTRA_COLORS[extraIdx % CATEGORY_EXTRA_COLORS.length];
        usedColors.add(col);
        return col;
    };
    const colors = cats.map(c => CATEGORY_COLORS[c] || nextExtraColor());

    chartInstance = new Chart(ctx, {
        type: "doughnut",
        data: {
            labels: cats,
            datasets: [{
                data: amounts,
                backgroundColor: colors,
                borderWidth: 0,
            }],
        },
        options: {
            responsive: true,
            maintainAspectRatio: false,
            plugins: {
                legend: {
                    position: "right",
                    labels: { color: chartLegendColor(), padding: 15 },
                },
                tooltip: {
                    callbacks: {
                        label: (ctx) => {
                            const value = ctx.parsed;
                            const total = amounts.reduce((a, b) => a + b, 0);
                            const pct = total > 0 ? ((value / total) * 100).toFixed(1) : 0;
                            return ` ${ctx.label}: NT$ ${value.toLocaleString()} (${pct}%)`;
                        }
                    }
                }
            }
        }
    });
}

// 分類排除 UI：列出目前有支出的分類，勾選要排除的分類
function renderCategoryFilter() {
    const box = document.getElementById("cat-filter");
    const list = document.getElementById("cat-filter-list");
    if (!latestStats || !box || !list) return;

    const cats = latestStats.by_category.map(c => c.category);
    if (cats.length === 0) {
        box.style.display = "none";
        return;
    }
    box.style.display = "block";

    // 清掉已不存在的分類的排除狀態
    excludedCats = new Set([...excludedCats].filter(c => cats.includes(c)));

    // 分類組沒變就只同步勾選狀態，避免每 5 秒重繪造成閃爍／失焦
    const key = cats.join("|");
    if (list.dataset.key === key) {
        list.querySelectorAll("input").forEach(cb => {
            cb.checked = excludedCats.has(cb.dataset.cat);
        });
        return;
    }
    list.dataset.key = key;

    list.innerHTML = cats.map(c => `
        <label class="cat-chip">
            <input type="checkbox" data-cat="${escapeHtml(c)}" ${excludedCats.has(c) ? "checked" : ""}>
            ${categoryLabel(c)}
        </label>
    `).join("");

    list.querySelectorAll("input").forEach(cb => {
        cb.addEventListener("change", () => {
            const cat = cb.dataset.cat;
            if (cb.checked) excludedCats.add(cat); else excludedCats.delete(cat);
            renderChart();
        });
    });
}

function updateBudgetWarning() {
    const budget = parseFloat(document.getElementById("budget-input").value);
    const warningEl = document.getElementById("budget-warning");

    if (!budget || budget <= 0) {
        warningEl.style.display = "none";
        return;
    }

    // 只統計選定區間內的支出，並折算為 TWD（與儀表板口徑一致）
    const spent = filteredRecords()
        .filter(r => r.type !== 1)
        .reduce((sum, r) => sum + toTwd(r.amount, r.currency), 0);
    const ratio = spent / budget;

    warningEl.style.display = "block";
    if (ratio >= 1.0) {
        warningEl.className = "budget-warning danger";
        warningEl.textContent = `已超支！支出 NT$ ${spent.toLocaleString()} 已達預算 ${(ratio * 100).toFixed(0)}%`;
    } else if (ratio >= 0.8) {
        warningEl.className = "budget-warning warning";
        warningEl.textContent = `注意！支出已達預算 ${(ratio * 100).toFixed(0)}%，請留意。`;
    } else {
        warningEl.style.display = "none";
    }
}

// ----------------------------------------------------------------------
// 渲染：月度統計
// ----------------------------------------------------------------------

function renderMonthly(stats) {
    const tbody = document.getElementById("monthly-body");
    const emptyState = document.getElementById("monthly-empty");

    if (!stats || stats.length === 0) {
        tbody.innerHTML = "";
        emptyState.style.display = "block";
        return;
    }
    emptyState.style.display = "none";

    const fmt = (v) => v.toLocaleString("zh-TW", { minimumFractionDigits: 2 });

    // 以最新月份優先顯示（API 回傳由舊到新，這裡反轉）
    tbody.innerHTML = [...stats].reverse().map(s => `
        <tr>
            <td>${s.month}</td>
            <td class="type-income">+${fmt(s.income)}</td>
            <td class="type-expense">-${fmt(s.expense)}</td>
            <td class="${s.balance >= 0 ? 'type-income' : 'type-expense'}">${fmt(s.balance)}</td>
        </tr>
    `).join("");
}

// ----------------------------------------------------------------------
// 渲染：分類管理
// ----------------------------------------------------------------------

function renderCategoryOptions() {
    const select = document.getElementById("form-category");
    const current = select.value;
    select.innerHTML = categories
        .map(c => `<option value="${escapeHtml(c)}">${escapeHtml(categoryLabel(c))}</option>`)
        .join("");
    // 保留原本選取的分類（若仍存在）
    if (categories.includes(current)) {
        select.value = current;
    }
}

function renderCategoryList() {
    const ul = document.getElementById("category-list");
    ul.innerHTML = categories.map(c => {
        const icon = categoryIcon(c);
        const iconHtml = icon
            ? icon
            : `<span class="category-dot" style="background:${categoryColor(c)}"></span>`;
        return `
        <li class="category-item">
            <button type="button" class="category-icon-btn" data-name="${escapeHtml(c)}"
                    title="點擊更換圖示">${iconHtml}</button>
            <span class="category-name">${escapeHtml(c)}</span>
            <button class="btn btn-sm btn-delete"
                    onclick="deleteCategory('${escapeHtml(c).replace(/'/g, "\\'")}')"
                    ${categories.length <= 1 ? "disabled" : ""}>刪除</button>
        </li>`;
    }).join("");

    // 點擊分類圖示 → 在該分類旁展開 emoji 選板更換圖示
    ul.querySelectorAll(".category-icon-btn").forEach(btn => {
        btn.addEventListener("click", () => toggleIconPalette(btn.dataset.name));
    });
}

// ----------------------------------------------------------------------
// 分類圖示：新增時選圖示、既有分類點擊更換
// ----------------------------------------------------------------------

function renderIconPicker() {
    // 新增分類表單下方的選板（重繪以反映目前選取狀態）
    const box = document.getElementById("icon-picker");
    if (!box) return;
    box.innerHTML = `<span class="icon-picker-label">圖示（可選）：</span>` +
        CATEGORY_ICON_PALETTE.map(e => `
            <button type="button" class="icon-pick-emoji${e === selectedNewIcon ? " selected" : ""}"
                    data-emoji="${e}">${e}</button>`).join("");
    box.querySelectorAll(".icon-pick-emoji").forEach(btn => {
        btn.addEventListener("click", () => {
            // 再點同一次＝取消選取
            selectedNewIcon = (selectedNewIcon === btn.dataset.emoji) ? "" : btn.dataset.emoji;
            renderIconPicker();
        });
    });
}

// 在分類清單中展開／收合某分類的圖示選板
function toggleIconPalette(name) {
    document.querySelectorAll(".icon-palette").forEach(p => p.remove());

    const li = document.querySelector(`.category-icon-btn[data-name="${CSS.escape(name)}"]`)
        ?.closest(".category-item");
    if (!li) return;

    const palette = document.createElement("div");
    palette.className = "icon-palette";
    palette.innerHTML =
        CATEGORY_ICON_PALETTE.map(e =>
            `<button type="button" class="icon-pick-emoji" data-emoji="${e}">${e}</button>`).join("") +
        `<button type="button" class="icon-palette-clear" title="移除此分類的自訂圖示">✕ 清除</button>`;
    li.appendChild(palette);

    palette.querySelectorAll(".icon-pick-emoji").forEach(btn => {
        btn.addEventListener("click", () => setCategoryIcon(name, btn.dataset.emoji));
    });
    palette.querySelector(".icon-palette-clear").addEventListener("click", () => setCategoryIcon(name, ""));
}

// 送出圖示變更（PUT /api/category_icons）；icon 空字串＝清除自訂圖示
async function setCategoryIcon(name, icon) {
    try {
        const res = await fetch(`${API_BASE}/category_icons`, {
            method: "PUT",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ name, icon }),
        });
        const data = await res.json().catch(() => ({}));
        if (res.ok) {
            categoryIcons = data.icons || {};
            renderCategoryOptions();
            renderCategoryList();
        } else {
            alert(data.error || "更換圖示失敗。");
        }
    } catch (err) {
        console.error("更換圖示失敗：", err);
        alert("更換圖示失敗，請確認伺服器是否運行中。");
    }
}

async function handleAddCategory(e) {
    e.preventDefault();
    const input = document.getElementById("category-name");
    const name = input.value.trim();
    if (!name) return;

    try {
        const res = await fetch(`${API_BASE}/categories`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ name: name, icon: selectedNewIcon }),
        });
        if (res.ok) {
            const data = await res.json();
            categories = data.categories;
            renderCategoryOptions();
            renderCategoryList();
            input.value = "";
            selectedNewIcon = "";
            renderIconPicker();
            refreshIcons();
        } else {
            const data = await res.json().catch(() => ({}));
            alert(data.error || "新增分類失敗。");
        }
    } catch (err) {
        console.error("新增分類失敗：", err);
        alert("新增分類失敗，請確認伺服器是否運行中。");
    }
}

async function deleteCategory(name) {
    if (categories.length <= 1) {
        alert("至少須保留一個分類。");
        return;
    }
    const used = allRecords.some(r => r.category === name);
    const msg = used
        ? `分類「${name}」仍有帳目使用，刪除後舊帳目的分類不會自動更改。確定刪除？`
        : `確定要刪除分類「${name}」？`;
    if (!confirm(msg)) return;

    try {
        const res = await fetch(`${API_BASE}/categories?name=${encodeURIComponent(name)}`,
            { method: "DELETE" });
        if (res.ok) {
            const data = await res.json();
            categories = data.categories;
            renderCategoryOptions();
            renderCategoryList();
            refreshIcons();
        } else {
            const data = await res.json().catch(() => ({}));
            alert(data.error || "刪除分類失敗。");
        }
    } catch (err) {
        console.error("刪除分類失敗：", err);
    }
}

async function handleResetCategories() {
    if (!confirm("確定要重設為 8 個預設分類？（自訂分類將被清除）")) return;

    try {
        // 先刪除所有非預設分類，再補回缺少的預設分類（重用既有 API）
        for (const c of [...categories]) {
            if (!DEFAULT_CATEGORIES.includes(c)) {
                await fetch(`${API_BASE}/categories?name=${encodeURIComponent(c)}`,
                    { method: "DELETE" });
            }
        }
        for (const c of DEFAULT_CATEGORIES) {
            if (!categories.includes(c)) {
                await fetch(`${API_BASE}/categories`, {
                    method: "POST",
                    headers: { "Content-Type": "application/json" },
                    body: JSON.stringify({ name: c }),
                });
            }
        }
        await loadCategories();
    } catch (err) {
        console.error("重設分類失敗：", err);
    }
}

// ----------------------------------------------------------------------
// 渲染：報表匯出
// ----------------------------------------------------------------------

async function exportReport() {
    const preview = document.getElementById("report-preview");
    preview.textContent = "報表產生中……";

    try {
        const res = await fetch(`${API_BASE}/report`);
        const data = await res.json();
        if (res.ok) {
            preview.textContent = data.report;
        } else {
            preview.textContent = `匯出失敗：${data.error || "未知錯誤"}`;
        }
    } catch (err) {
        console.error("匯出報表失敗：", err);
        preview.textContent = "匯出失敗，請確認伺服器是否運行中。";
    }
}

// ----------------------------------------------------------------------
// F2：CSV 匯出匯入（預覽比對 → 確認後寫入，ID 由後端重新配號）
// ----------------------------------------------------------------------

let importPending = null;   // 待確認寫入的合法帳目清單

async function exportCsv() {
    const start = document.getElementById("export-start").value;
    const end = document.getElementById("export-end").value;
    if (start && end && start > end) {
        alert("起始日期不可以晚於結束日期。");
        return;
    }
    const params = [];
    if (start) params.push("start=" + encodeURIComponent(start));
    if (end) params.push("end=" + encodeURIComponent(end));
    const url = `${API_BASE}/records/export` + (params.length ? "?" + params.join("&") : "");
    try {
        const res = await fetch(url);
        if (!res.ok) {
            const data = await res.json().catch(() => ({}));
            alert(data.error || "匯出失敗。");
            return;
        }
        // 從伺服器附件標頭取檔名（含時間區間），失敗時退回預設
        const disp = res.headers.get("Content-Disposition") || "";
        const match = disp.match(/filename="?([^"]+)"?/);
        const blob = await res.blob();
        const a = document.createElement("a");
        a.href = URL.createObjectURL(blob);
        a.download = match ? match[1] : "smartledger_records.csv";
        document.body.appendChild(a);
        a.click();
        a.remove();
        URL.revokeObjectURL(a.href);
    } catch (err) {
        console.error("CSV 匯出失敗：", err);
        alert("匯出失敗，請確認伺服器是否運行中。");
    }
}

async function handleImportFile(event) {
    const file = event.target.files && event.target.files[0];
    event.target.value = "";   // 清空讓同一檔案可重複選取
    if (!file) return;

    const preview = document.getElementById("import-preview");
    const status = document.getElementById("import-status");
    status.textContent = "解析中……";
    preview.style.display = "none";
    importPending = null;

    try {
        const text = await file.text();
        const res = await fetch(`${API_BASE}/records/import/preview`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ csv: text }),
        });
        // 先讀文字再解析 JSON：伺服器回非 JSON 回應（例如舊版程式、404 頁面）
        // 時給出明確提示，不會落入 catch 的模糊錯誤
        const raw = await res.text();
        let data;
        try {
            data = JSON.parse(raw);
        } catch {
            status.textContent = `伺服器回應異常（HTTP ${res.status}），請重新整理頁面（Ctrl/Cmd+Shift+R）後再試。`;
            return;
        }
        if (!res.ok) {
            status.textContent = `預覽失敗：${data.error || "未知錯誤"}`;
            return;
        }
        if (!data.valid_count) {
            status.textContent = "沒有可匯入的合法資料。";
            renderImportErrors(data.errors);
            return;
        }
        importPending = data.records;
        status.textContent = "";
        renderImportPreview(file.name, data);
    } catch (err) {
        console.error("CSV 匯入預覽失敗：", err);
        status.textContent = `預覽失敗：${err && err.message ? err.message : err}`;
    }
}

function renderImportErrors(errors) {
    const preview = document.getElementById("import-preview");
    if (!errors || !errors.length) { preview.style.display = "none"; return; }
    preview.style.display = "block";
    preview.innerHTML = "<strong>錯誤明細：</strong><br>"
        + errors.map(e => escapeHtml(e)).join("<br>");
}

function renderImportPreview(name, data) {
    const preview = document.getElementById("import-preview");
    const rows = data.records.slice(0, 20);   // 只顯示前 20 筆
    let html = `<strong>檔案：</strong>${escapeHtml(name)}<br>`
        + `<strong>合法資料：</strong>${data.valid_count} 筆`
        + (data.error_count ? `（<span style="color:#c0392b;">${data.error_count} 筆將被跳過</span>）` : "")
        + "<br><table style=\"width:100%;border-collapse:collapse;font-size:.85rem;\">"
        + "<thead><tr>"
        + ["日期", "類型", "分類", "金額", "幣別", "備註"]
            .map(h => `<th style=\"text-align:left;border-bottom:1px solid #ddd;padding:4px 6px;\">${h}</th>`)
            .join("")
        + "</tr></thead><tbody>"
        + rows.map(r => `<tr>`
            + [r.date, r.type ? "收入" : "支出", r.category,
               Number(r.amount).toFixed(2), r.currency, r.note || ""]
                .map(c => `<td style=\"border-bottom:1px solid #f0f0f0;padding:4px 6px;\">${escapeHtml(String(c))}</td>`)
                .join("")
            + "</tr>").join("")
        + "</tbody></table>";
    if (data.valid_count > rows.length) {
        html += `<p class="hint">……另有 ${data.valid_count - rows.length} 筆未顯示。</p>`;
    }
    if (data.errors && data.errors.length) {
        html += "<p class=\"hint\" style=\"color:#c0392b;\">錯誤範例："
            + data.errors.slice(0, 5).map(e => escapeHtml(e)).join("；") + "</p>";
    }
    html += `<div class="ai-row ai-row-actions">`
        + `<button type="button" class="btn btn-primary" id="btn-import-confirm">確認匯入 ${data.valid_count} 筆</button>`
        + `</div>`;
    preview.style.display = "block";
    preview.innerHTML = html;
    document.getElementById("btn-import-confirm").addEventListener("click", confirmImport);
}

async function confirmImport() {
    if (!importPending || !importPending.length) return;
    const status = document.getElementById("import-status");
    status.textContent = "寫入中……";
    try {
        const res = await fetch(`${API_BASE}/records/import/confirm`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ records: importPending }),
        });
        const raw = await res.text();
        let data;
        try {
            data = JSON.parse(raw);
        } catch {
            status.textContent = `伺服器回應異常（HTTP ${res.status}），請重新整理頁面後再試。`;
            return;
        }
        if (res.ok) {
            status.textContent = `匯入完成：新增 ${data.imported} 筆。`;
            importPending = null;
            document.getElementById("import-preview").style.display = "none";
            await loadRecords();   // 重新整理帳目列表
            await loadStats();     // 同步更新摘要與圖表
        } else {
            status.textContent = `匯入失敗：${data.error || "未知錯誤"}`;
        }
    } catch (err) {
        console.error("CSV 匯入確認失敗：", err);
        status.textContent = `匯入失敗：${err && err.message ? err.message : err}`;
    }
}

// AI 可能回傳的同義分類 → 對應到共用分類清單（降低無法對應的機率）
const AI_CATEGORY_SYNONYMS = {
    "餐飲": "飲食", "食物": "飲食", "餐費": "飲食", "吃喝": "飲食",
    "Food": "飲食", "Dining": "飲食",
    "車資": "交通", "Transport": "交通",
    "遊樂": "娛樂", "玩樂": "娛樂", "Fun": "娛樂",
    "房租": "居住", "Housing": "居住",
    "看診": "醫療", "醫藥": "醫療", "Medical": "醫療",
    "消費": "購物", "採購": "購物", "Shopping": "購物",
    "薪水": "薪資", "Salary": "薪資",
};

function mapAiCategory(cat) {
    if (categories.includes(cat)) return cat;
    const mapped = AI_CATEGORY_SYNONYMS[cat];
    if (mapped && categories.includes(mapped)) return mapped;
    // 真的無法對應時退回「其他」，讓使用者確認時可自行調整
    return categories.includes("其他") ? "其他" : categories[0];
}

// 目前預覽中的批量解析結果（確認新增前暫存於前端）
let batchRecords = [];
let batchSkipped = 0;

async function handleAiParse() {
    const input = document.getElementById("ai-input");
    const btn = document.getElementById("btn-ai-parse");
    const text = input.value.trim();
    if (!text) {
        setAiStatus("請輸入記帳內容，例如：「機票500歐元(信用卡)、衣服200人民幣（現金）」（單行可多筆、可多行批量）。", "error");
        return;
    }

    btn.disabled = true;
    hideBatchPreview();
    setAiStatus("AI 解析中…（推理模型約需數秒至數十秒）", "loading");

    try {
        const resp = await fetch(`${API_BASE}/ai-parse`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ text }),
        });
        const data = await resp.json();
        if (data.ok && Array.isArray(data.records) && data.records.length) {
            showBatchPreview(data.records, data.skipped || 0);
        } else {
            // 離線安全機制：解析失敗只提示，不影響手動輸入
            setAiStatus(data.error || "AI 解析失敗，請改用手動輸入。", "error");
        }
    } catch (err) {
        setAiStatus("無法連線伺服器，請確認伺服器是否運行中，或改用手動輸入。", "error");
    } finally {
        btn.disabled = false;
    }
}

// 顯示批量解析預覽清單：可刪除單筆，確認後批次新增
function showBatchPreview(records, skipped) {
    batchRecords = records.map(r => ({ ...r }));
    batchSkipped = skipped || 0;
    renderBatchPreview();
    document.getElementById("ai-preview").style.display = "block";
    setAiStatus("", "");
}

function hideBatchPreview() {
    batchRecords = [];
    batchSkipped = 0;
    const box = document.getElementById("ai-preview");
    box.innerHTML = "";
    box.style.display = "none";
}

function renderBatchPreview() {
    const box = document.getElementById("ai-preview");

    let html = `<div class="ai-preview-head">解析出 ${batchRecords.length} 筆帳目`;
    if (batchSkipped > 0) {
        html += `（另有 ${batchSkipped} 筆無法解析，已跳過）`;
    }
    html += "，確認無誤後按「確認新增」：";
    html += `</div><div class="ai-preview-list">`;
    batchRecords.forEach((rec, idx) => {
        const typeText = rec.type === "income" ? "收入" : "支出";
        const noteText = rec.note ? "｜" + escapeHtml(rec.note) : "";
        const payText = rec.payment ? "｜" + escapeHtml(rec.payment) : "";
        const curText = (rec.currency && rec.currency !== "TWD") ? "｜" + escapeHtml(rec.currency) : "";
        html += `<div class="ai-preview-item">
            <span class="ai-preview-info">${rec.date}｜${typeText}｜${escapeHtml(categoryLabel(rec.category))}｜${Number(rec.amount).toFixed(2)}${curText}${payText}${noteText}</span>
            <button type="button" class="ai-preview-del" data-idx="${idx}" title="刪除這筆">×</button>
        </div>`;
    });
    html += `</div>
        <button type="button" class="btn btn-primary btn-batch-confirm" id="btn-batch-confirm">確認新增（${batchRecords.length} 筆）</button>`;

    box.innerHTML = html;

    box.querySelectorAll(".ai-preview-del").forEach(btn => {
        btn.addEventListener("click", () => {
            batchRecords.splice(Number(btn.dataset.idx), 1);
            if (batchRecords.length === 0) hideBatchPreview();
            else renderBatchPreview();
        });
    });
    document.getElementById("btn-batch-confirm").addEventListener("click", confirmBatchAdd);
}

// 批次新增：逐筆 POST /api/records，全成功即關閉 Modal 並刷新清單
async function confirmBatchAdd() {
    if (batchRecords.length === 0) return;
    const btn = document.getElementById("btn-batch-confirm");
    btn.disabled = true;

    const total = batchRecords.length;
    let ok = 0, fail = 0;
    for (const rec of batchRecords) {
        try {
            const resp = await fetch(`${API_BASE}/records`, {
                method: "POST",
                headers: { "Content-Type": "application/json" },
                body: JSON.stringify({
                    date: rec.date,
                    type: rec.type === "income" ? 1 : 0,
                    category: mapAiCategory(rec.category),
                    amount: rec.amount,
                    note: rec.note,
                    payment: rec.payment || "現金",
                    currency: rec.currency || "TWD",
                }),
            });
            if (resp.ok) ok++; else fail++;
        } catch (err) {
            fail++;
        }
        setAiStatus(`新增中…（${ok + fail}/${total}）`, "loading");
    }

    if (fail === 0) {
        await loadRecords();
        await loadStats();
        closeModal();
    } else {
        // 失敗的筆數保留在預覽清單中，可修正後重試
        setAiStatus(`新增完成：成功 ${ok} 筆、失敗 ${fail} 筆，失敗的已保留在清單中可重試。`, "error");
        batchRecords = batchRecords.slice(ok);
        renderBatchPreview();
    }
}

function setAiStatus(msg, kind) {
    const el = document.getElementById("ai-status");
    el.textContent = msg;
    el.className = "ai-status" + (kind ? " ai-" + kind : "");
}

// ----------------------------------------------------------------------
// 需求⑤：自備 AI 設定（端點／金鑰／模型，依帳號儲存於伺服器）
// ----------------------------------------------------------------------

async function refreshAiSettings() {
    // 更新 AI 助手頁的「目前來源」提示
    const el = document.getElementById("ai-settings-source");
    if (!el) return;
    try {
        const res = await fetch(`${API_BASE}/ai-settings`);
        const s = await res.json();
        if (res.ok && s.active === "user") {
            el.textContent = "目前使用自備 AI：" + s.base_url;
        } else if (res.ok && s.builtin_available) {
            el.textContent = "目前使用內建 AI（" + s.builtin_model + "）";
        } else {
            el.textContent = "尚未設定 AI 端點";
        }
    } catch (e) {
        el.textContent = "";
    }
}

function setAiSettingsStatus(msg, kind) {
    const el = document.getElementById("ai-settings-status");
    el.textContent = msg;
    el.className = "ai-status" + (kind ? " ai-" + kind : "");
}

async function openAiSettings() {
    document.getElementById("ai-settings-modal").style.display = "flex";
    setAiSettingsStatus("", "");
    document.getElementById("ai-settings-key").value = "";
    try {
        const res = await fetch(`${API_BASE}/ai-settings`);
        const s = await res.json();
        if (res.ok) {
            document.getElementById("ai-settings-url").value = s.base_url || "";
            document.getElementById("ai-settings-model").value = s.model || "";
            document.getElementById("ai-settings-key").placeholder =
                s.api_key_masked ? "已儲存：" + s.api_key_masked + "（留空不更改）"
                                 : "本地模型（Ollama／LM Studio）可留空";
        }
    } catch (e) { /* 離線時仍可手動輸入 */ }
}

async function saveAiSettings(e) {
    e.preventDefault();
    setAiSettingsStatus("儲存中…", "loading");
    try {
        const res = await fetch(`${API_BASE}/ai-settings`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({
                base_url: document.getElementById("ai-settings-url").value.trim(),
                model: document.getElementById("ai-settings-model").value.trim(),
                api_key: document.getElementById("ai-settings-key").value,
            }),
        });
        const s = await res.json();
        if (s.ok) {
            setAiSettingsStatus(s.message, "success");
            document.getElementById("ai-settings-key").value = "";
            refreshAiSettings();
        } else {
            setAiSettingsStatus(s.error || "儲存失敗。", "error");
        }
    } catch (err) {
        setAiSettingsStatus("網路錯誤：" + err.message, "error");
    }
}

async function testAiSettings() {
    setAiSettingsStatus("測試連線中（最多 30 秒）…", "loading");
    try {
        const res = await fetch(`${API_BASE}/ai-settings/test`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({
                base_url: document.getElementById("ai-settings-url").value.trim(),
                model: document.getElementById("ai-settings-model").value.trim(),
                api_key: document.getElementById("ai-settings-key").value,
            }),
        });
        const s = await res.json();
        setAiSettingsStatus(s.ok ? s.message : (s.error || "連線失敗。"),
                            s.ok ? "success" : "error");
    } catch (err) {
        setAiSettingsStatus("網路錯誤：" + err.message, "error");
    }
}

async function clearAiSettings() {
    if (!confirm("確定清除自備 AI 設定？之後將改用內建 AI。")) return;
    try {
        const res = await fetch(`${API_BASE}/ai-settings`, { method: "DELETE" });
        const s = await res.json();
        setAiSettingsStatus(s.message || "已清除。", "success");
        document.getElementById("ai-settings-url").value = "";
        document.getElementById("ai-settings-model").value = "";
        document.getElementById("ai-settings-key").value = "";
        refreshAiSettings();
    } catch (err) {
        setAiSettingsStatus("網路錯誤：" + err.message, "error");
    }
}

// ----------------------------------------------------------------------
// AI 智能問答（依帳目資料回答花費疑問）
// ----------------------------------------------------------------------

function setQueryStatus(msg, kind) {
    const el = document.getElementById("ai-query-status");
    el.textContent = msg;
    el.className = "ai-status" + (kind ? " ai-" + kind : "");
}

async function handleAiQuery() {
    const input = document.getElementById("ai-query-input");
    const btn = document.getElementById("btn-ai-query");
    const answer = document.getElementById("ai-query-answer");
    const question = input.value.trim();

    if (!question) {
        setQueryStatus("請輸入問題，例如：「我花多少錢在五十嵐」。", "error");
        return;
    }

    btn.disabled = true;
    setQueryStatus("AI 思考中…（推理模型約需數秒至數十秒）", "loading");
    answer.style.display = "none";
    answer.textContent = "";

    try {
        const resp = await fetch(`${API_BASE}/ai-query`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ question }),
        });
        const data = await resp.json();

        if (data.ok && data.answer) {
            setQueryStatus("回答完成", "success");
            answer.textContent = data.answer;
            answer.style.display = "block";
        } else {
            setQueryStatus(data.error || "AI 問答失敗，請稍後再試。", "error");
        }
    } catch (e) {
        setQueryStatus("無法連線伺服器：" + e.message, "error");
    } finally {
        btn.disabled = false;
    }
}

// ----------------------------------------------------------------------

function setAdviceStatus(msg, kind) {
    const el = document.getElementById("ai-advice-status");
    el.textContent = msg;
    el.className = "ai-status" + (kind ? " ai-" + kind : "");
}

async function handleAiAdvice() {
    const btn = document.getElementById("btn-ai-advice");
    const result = document.getElementById("ai-advice-result");

    btn.disabled = true;
    setAdviceStatus("AI 分析中…（推理模型約需數秒至數十秒）", "loading");
    result.style.display = "none";
    result.textContent = "";

    try {
        const resp = await fetch(`${API_BASE}/ai-advice`, { method: "POST" });
        const data = await resp.json();

        if (data.ok && data.advice) {
            setAdviceStatus("分析完成", "success");
            result.textContent = data.advice;
            result.style.display = "block";
        } else {
            // AI 失敗：有本地摘要就一併顯示，確保使用者看得到財務現況
            setAdviceStatus(data.error || "AI 分析失敗，請稍後再試。", "error");
            if (data.fallback) {
                result.textContent = "【本地摘要分析】\n" + data.fallback;
                result.style.display = "block";
            }
        }
    } catch (e) {
        setAdviceStatus("無法連線伺服器：" + e.message, "error");
    } finally {
        btn.disabled = false;
    }
}

// ----------------------------------------------------------------------
// 需求⑥：帳目照片（拍照／上傳／預覽／移除）
// ----------------------------------------------------------------------

const PHOTO_MAX_BYTES = 5 * 1024 * 1024;   // 與後端上限一致

// file input change：把選取的圖片讀成 data URI 並顯示預覽
function handlePhotoFile(e) {
    const file = e.target.files && e.target.files[0];
    e.target.value = "";   // 清空讓同一檔案可重複選取
    if (!file) return;

    if (!/^image\/(jpeg|png|webp)$/.test(file.type)) {
        alert("僅支持 JPEG／PNG／WebP 圖片。");
        return;
    }
    if (file.size > PHOTO_MAX_BYTES) {
        alert("照片超過 5MB 上限。");
        return;
    }

    const reader = new FileReader();
    reader.onload = () => {
        photoDataUri = reader.result;
        photoRemoved = false;
        showPhotoPreview(photoDataUri);
    };
    reader.onerror = () => alert("照片讀取失敗，請重試。");
    reader.readAsDataURL(file);
}

// 移除照片：有新選的圖就丟棄；編輯既有帳目時標記刪除（儲存送 photo:""）
function removePhoto() {
    photoDataUri = null;
    if (existingPhoto) photoRemoved = true;
    hidePhotoPreview();
}

function showPhotoPreview(src) {
    document.getElementById("photo-preview-img").src = src;
    document.getElementById("photo-preview").style.display = "flex";
}

function hidePhotoPreview() {
    document.getElementById("photo-preview").style.display = "none";
    document.getElementById("photo-preview-img").src = "";
}

// ----------------------------------------------------------------------
// Modal 控制
// ----------------------------------------------------------------------

function openModal(record = null) {
    const modal = document.getElementById("record-modal");
    const title = document.getElementById("modal-title");
    const form = document.getElementById("record-form");

    form.reset();
    document.getElementById("form-id").value = "";
    document.getElementById("ai-input").value = "";
    setAiStatus("", "");
    hideBatchPreview();

    // 需求⑥：重設照片狀態（編輯時顯示既有照片）
    photoDataUri = null;
    photoRemoved = false;
    existingPhoto = record ? (record.photo || "") : "";
    if (existingPhoto) {
        showPhotoPreview(`/photos/${encodeURIComponent(existingPhoto)}`);
    } else {
        hidePhotoPreview();
    }

    if (record) {
        title.textContent = "編輯帳目";
        document.getElementById("form-id").value = record.id;
        document.getElementById("form-date").value = record.date;
        document.querySelector(`input[name="form-type"][value="${record.type}"]`).checked = true;
        document.getElementById("form-category").value = record.category;
        document.getElementById("form-amount").value = record.amount;
        document.getElementById("form-payment").value = record.payment || "現金";
        document.getElementById("form-currency").value = record.currency || "TWD";
        document.getElementById("form-note").value = record.note;
        // 時間戳顯示：編輯既有帳目時呈現新增／上次編輯時間（舊資料可能無記錄）
        const tsEl = document.getElementById("record-timestamps");
        const created = record.created_at || "";
        const updated = record.updated_at || "";
        if (created || updated) {
            const parts = [];
            if (created) parts.push(`新增時間：${created}`);
            if (updated) parts.push(`上次編輯：${updated}`);
            tsEl.textContent = parts.join("｜");
            tsEl.style.display = "block";
        } else {
            tsEl.style.display = "none";
        }
    } else {
        title.textContent = "新增帳目";
        // 預設日期為今天
        document.getElementById("form-date").value = new Date().toISOString().split("T")[0];
        document.getElementById("form-payment").value = "現金";
        document.getElementById("form-currency").value = "TWD";
        document.getElementById("record-timestamps").style.display = "none";
    }

    modal.style.display = "flex";
}

function closeModal() {
    document.getElementById("record-modal").style.display = "none";
}

function editRecord(id) {
    const record = allRecords.find(r => r.id === id);
    if (record) openModal(record);
}

function handleSubmit(e) {
    e.preventDefault();

    const id = document.getElementById("form-id").value;
    const record = {
        date: document.getElementById("form-date").value,
        type: parseInt(document.querySelector('input[name="form-type"]:checked').value),
        category: document.getElementById("form-category").value,
        amount: parseFloat(document.getElementById("form-amount").value),
        payment: document.getElementById("form-payment").value,
        currency: document.getElementById("form-currency").value,
        note: document.getElementById("form-note").value,
    };

    // 需求⑥：有新照片送 photo_data（data URI）；移除既有照片送 photo:""
    if (photoDataUri) {
        record.photo_data = photoDataUri;
    } else if (photoRemoved) {
        record.photo = "";
    }

    if (id) {
        saveRecord(record, parseInt(id));
    } else {
        saveRecord(record, null);
    }
}

// ----------------------------------------------------------------------
// 幣別換算模組（核心邏輯在 C 版 src/currency.c，後端以 subprocess 呼叫）
// ----------------------------------------------------------------------

// 與 C 版 currency.h 一致的 fallback（後端正常會直接回傳 currencies）
const CURRENCY_FALLBACK = [
    { code: "TWD", name: "台幣" }, { code: "USD", name: "美元" },
    { code: "JPY", name: "日圓" }, { code: "EUR", name: "歐元" },
    { code: "CNY", name: "人民幣" }, { code: "KRW", name: "韓元" },
    { code: "HKD", name: "港幣" }, { code: "GBP", name: "英鎊" },
    { code: "SGD", name: "新加坡幣" }, { code: "THB", name: "泰銖" },
];

let currencyRates = null;   // { CODE: rate }（USD 基準）
let currencyListLoaded = false;

async function loadRates(force) {
    const status = document.getElementById("currency-status");
    try {
        const res = await fetch(`${API_BASE}/rates`);
        const data = await res.json();
        if (!data.ok) {
            status.textContent = data.error || "無法取得匯率。";
            return;
        }
        currencyRates = data.rates;
        status.textContent = `匯率來源：${data.source === "live" ? "線上即時" : "本機快取"}`;

        // 初次載入時填入下拉選單
        if (!currencyListLoaded) {
            const list = Array.isArray(data.currencies) ? data.currencies : CURRENCY_FALLBACK;
            const fromSel = document.getElementById("currency-from");
            const toSel = document.getElementById("currency-to");
            fromSel.innerHTML = "";
            toSel.innerHTML = "";
            list.forEach(c => {
                const opt1 = new Option(`${c.code}（${c.name}）`, c.code);
                const opt2 = new Option(`${c.code}（${c.name}）`, c.code);
                fromSel.add(opt1);
                toSel.add(opt2);
            });
            fromSel.value = "TWD";
            toSel.value = "USD";
            currencyListLoaded = true;
        }

        // 更新匯率參考表
        const tbody = document.getElementById("currency-rates-body");
        tbody.innerHTML = "";
        (data.currencies || CURRENCY_FALLBACK).forEach(c => {
            const rate = currencyRates[c.code];
            if (rate === undefined) return;
            const tr = document.createElement("tr");
            tr.innerHTML = `<td>${escapeHtml(c.code)}</td>` +
                `<td>${escapeHtml(c.name)}</td>` +
                `<td>${rate.toFixed(4)}</td>`;
            tbody.appendChild(tr);
        });
        document.getElementById("currency-rates-table").style.display = "table";
    } catch (err) {
        status.textContent = "載入匯率失敗：" + err.message;
    }
}

async function handleCurrencyConvert(e) {
    e.preventDefault();
    const status = document.getElementById("currency-status");
    const resultBox = document.getElementById("currency-result");
    const amount = parseFloat(document.getElementById("currency-amount").value);
    const from = document.getElementById("currency-from").value;
    const to = document.getElementById("currency-to").value;

    if (!(amount > 0)) {
        status.textContent = "請輸入大於 0 的金額。";
        resultBox.style.display = "none";
        return;
    }

    status.textContent = "換算中...";
    resultBox.style.display = "none";
    try {
        const res = await fetch(`${API_BASE}/convert`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ amount, from, to }),
        });
        const data = await res.json();
        if (!data.ok) {
            status.textContent = data.error || "換算失敗。";
            return;
        }
        status.textContent = `匯率來源：${data.source === "live" ? "線上即時" : "本機快取"}`;
        resultBox.innerHTML =
            `${amount.toLocaleString()} ${escapeHtml(data.from_name)}（${escapeHtml(data.from)}）` +
            ` ＝ <span class="currency-value">${data.result.toLocaleString(undefined, { minimumFractionDigits: 2, maximumFractionDigits: 2 })} ${escapeHtml(data.to_name)}（${escapeHtml(data.to)}）</span>`;
        resultBox.style.display = "block";
    } catch (err) {
        status.textContent = "換算失敗：" + err.message;
    }
}

function swapCurrencies() {
    const fromSel = document.getElementById("currency-from");
    const toSel = document.getElementById("currency-to");
    const tmp = fromSel.value;
    fromSel.value = toSel.value;
    toSel.value = tmp;
}

// ----------------------------------------------------------------------
// 決策轉盤模組（選項存於 data/wheel_options.txt，隨機邏輯在 C 版 src/wheel.c）
// ----------------------------------------------------------------------

const WHEEL_DEFAULTS = ["披薩", "壽司", "拉麵", "炸雞", "漢堡", "火鍋"];
const WHEEL_MAX_OPTIONS = 20;
let wheelOptions = [];        // 目前選項（與後端同步）
let wheelSpinning = false;    // 轉動動畫進行中（防止重複點擊）

async function loadWheel() {
    const status = document.getElementById("wheel-status");
    status.textContent = "載入選項中...";
    try {
        const res = await fetch(`${API_BASE}/wheel`);
        const data = await res.json();
        if (!data.ok) {
            status.textContent = data.error || "載入失敗。";
            return;
        }
        wheelOptions = data.options;
        status.textContent = "";
        renderWheel();
    } catch (err) {
        status.textContent = "載入失敗：" + err.message;
    }
}

function renderWheel() {
    const list = document.getElementById("wheel-options");
    const empty = document.getElementById("wheel-empty");
    list.innerHTML = "";
    empty.style.display = wheelOptions.length ? "none" : "block";
    wheelOptions.forEach((opt, idx) => {
        const li = document.createElement("li");
        li.className = "wheel-chip";
        const span = document.createElement("span");
        span.textContent = opt;
        const del = document.createElement("button");
        del.type = "button";
        del.textContent = "✕";
        del.title = "刪除「" + opt + "」";
        del.addEventListener("click", () => handleWheelDelete(idx));
        li.appendChild(span);
        li.appendChild(del);
        list.appendChild(li);
    });
}

async function handleWheelSpin() {
    if (wheelSpinning) return;
    const status = document.getElementById("wheel-status");
    const display = document.getElementById("wheel-display");
    if (wheelOptions.length === 0) {
        status.textContent = "請先新增選項。";
        return;
    }
    wheelSpinning = true;
    status.textContent = "轉動中...";
    display.classList.remove("winner");
    try {
        // 選項已即時儲存，這裡帶入目前清單讓 C 版選出結果
        const res = await fetch(`${API_BASE}/wheel/spin`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ options: wheelOptions }),
        });
        const data = await res.json();
        if (!data.ok) {
            status.textContent = data.error || "轉動失敗。";
            wheelSpinning = false;
            return;
        }
        // 動畫：快速輪播後停在結果上
        const total = wheelOptions.length;
        const winnerIdx = data.options.indexOf(data.winner);
        let step = 0;
        const spins = 16;   // 輪播幀數（與 C 版終端機動畫一致）
        await new Promise(resolve => {
            const timer = setInterval(() => {
                const pos = ((winnerIdx + total - (spins - step)) % total + total) % total;
                display.textContent = data.options[pos];
                step++;
                if (step >= spins) {
                    clearInterval(timer);
                    resolve();
                }
            }, 90);
        });
        display.textContent = data.winner;
        display.classList.add("winner");
        status.textContent = "";
    } catch (err) {
        status.textContent = "轉動失敗：" + err.message;
    }
    wheelSpinning = false;
}

async function saveWheelOptions() {
    const res = await fetch(`${API_BASE}/wheel/options`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ options: wheelOptions }),
    });
    const data = await res.json();
    if (!data.ok) {
        throw new Error(data.error || "儲存失敗");
    }
}

async function handleWheelAdd(e) {
    e.preventDefault();
    const status = document.getElementById("wheel-status");
    const input = document.getElementById("wheel-new-option");
    const name = input.value.trim();
    if (!name) {
        status.textContent = "選項不可空白。";
        return;
    }
    if (name.includes("|")) {
        status.textContent = "選項不可包含「|」字元。";
        return;
    }
    if (new TextEncoder().encode(name).length > 64) {
        status.textContent = "單一選項不可超過 64 字元。";
        return;
    }
    if (wheelOptions.length >= WHEEL_MAX_OPTIONS) {
        status.textContent = `已達選項上限 ${WHEEL_MAX_OPTIONS} 個，請先刪除再新增。`;
        return;
    }
    if (wheelOptions.includes(name)) {
        status.textContent = `選項「${name}」已存在。`;
        return;
    }
    wheelOptions.push(name);
    try {
        await saveWheelOptions();
        input.value = "";
        status.textContent = `已新增選項「${name}」。`;
        renderWheel();
    } catch (err) {
        wheelOptions.pop();   // 儲存失敗：還原
        status.textContent = "儲存失敗：" + err.message;
    }
}

async function handleWheelDelete(idx) {
    if (wheelSpinning) return;
    const status = document.getElementById("wheel-status");
    const removed = wheelOptions[idx];
    wheelOptions.splice(idx, 1);
    try {
        await saveWheelOptions();
        status.textContent = `已刪除選項「${removed}」。`;
        renderWheel();
    } catch (err) {
        wheelOptions.splice(idx, 0, removed);   // 儲存失敗：還原
        status.textContent = "刪除失敗：" + err.message;
    }
}

async function handleWheelReset() {
    if (wheelSpinning) return;
    const status = document.getElementById("wheel-status");
    const prev = wheelOptions;
    wheelOptions = WHEEL_DEFAULTS.slice();
    try {
        await saveWheelOptions();
        status.textContent = "已重設為預設選項。";
        renderWheel();
    } catch (err) {
        wheelOptions = prev;   // 儲存失敗：還原
        status.textContent = "重設失敗：" + err.message;
    }
}

// ----------------------------------------------------------------------
// 工具函式
// ----------------------------------------------------------------------

function escapeHtml(str) {
    const div = document.createElement("div");
    div.textContent = str;
    return div.innerHTML;
}
// ----------------------------------------------------------------------
// 分帳模組（群組共同支出，資料存於 data/shared/，與個人記帳獨立）
// ----------------------------------------------------------------------

// 身分儲存：{ "<group_id>": { member_id, owner_key? } }，存於 localStorage
// owner_key 僅建立者擁有，用於刪除他人帳目與查看分享連結
let currentGroupId = null;   // 目前開啟的群組
let currentGroupDetail = null;

function splitIdentities() {
    try {
        return JSON.parse(localStorage.getItem("splitIdentities") || "{}");
    } catch (e) {
        return {};
    }
}

function saveSplitIdentity(groupId, identity) {
    const store = splitIdentities();
    store[groupId] = identity;
    localStorage.setItem("splitIdentities", JSON.stringify(store));
}

function myIdentity(groupId) {
    return splitIdentities()[groupId] || null;
}

function splitStatus(msg, isError) {
    const el = document.getElementById("split-status");
    el.textContent = msg || "";
    el.className = "ai-status" + (isError ? " ai-error" : "");
}

function fmtNT(amount) {
    return "NT$ " + Number(amount).toLocaleString("zh-TW", { minimumFractionDigits: 2 });
}

// ----- 群組列表 -----

async function loadSplitGroups() {
    showGroupList();
    try {
        const res = await fetch(`${API_BASE}/groups`);
        const groups = await res.json();
        renderGroupList(groups);
    } catch (err) {
        splitStatus("載入群組失敗：" + err.message, true);
    }
}

function renderGroupList(groups) {
    const listEl = document.getElementById("group-list");
    const emptyEl = document.getElementById("group-empty");
    splitStatus("");

    if (!groups.length) {
        listEl.innerHTML = "";
        emptyEl.style.display = "block";
        return;
    }
    emptyEl.style.display = "none";

    const identities = splitIdentities();
    listEl.innerHTML = groups.map(g => {
        const identity = identities[g.group_id];
        const badge = identity
            ? (identity.owner_key
                ? `<span class="chip chip-owner">建立者</span>`
                : `<span class="chip chip-joined">已加入</span>`)
            : "";
        // 需求②：建立者可重新命名／刪除群組
        const ownerBtns = identity?.owner_key ? `
            <div class="group-card-actions">
                <button class="btn btn-small" data-action="edit" data-gid="${g.group_id}" data-name="${escapeHtml(g.name)}">改名</button>
                <button class="btn btn-small btn-delete" data-action="delete" data-gid="${g.group_id}">刪除</button>
            </div>` : "";
        return `
            <div class="group-card" onclick="openGroup(${g.group_id})">
                <div class="group-card-name">${escapeHtml(g.name)}</div>
                <div class="group-card-meta">${g.member_count} 位成員・建立於 ${escapeHtml(g.created_at)}</div>
                ${badge}
                ${ownerBtns}
            </div>`;
    }).join("");
}

function showGroupList() {
    currentGroupId = null;
    currentGroupDetail = null;
    document.getElementById("split-detail-view").style.display = "none";
    document.getElementById("split-list-view").style.display = "block";
}

// ----- 建立群組 -----

function openGroupModal() {
    document.getElementById("group-form").reset();
    // 建立者名稱綁定登入帳號（input 為唯讀，直接顯示）
    document.getElementById("group-owner-name").value =
        currentUser ? currentUser.name : "";
    document.getElementById("group-modal").style.display = "flex";
    document.getElementById("group-name").focus();
}

function closeGroupModal() {
    document.getElementById("group-modal").style.display = "none";
}

async function handleCreateGroup(e) {
    e.preventDefault();
    const name = document.getElementById("group-name").value.trim();
    const ownerName = document.getElementById("group-owner-name").value.trim();
    if (!name || !ownerName) return;

    try {
        const res = await fetch(`${API_BASE}/groups`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ name, owner_name: ownerName }),
        });
        const data = await res.json();
        if (!res.ok) throw new Error(data.error || "建立失敗");

        // 保存建立者身分（含 owner_key，僅此一次機會）
        saveSplitIdentity(data.group.group_id, {
            member_id: data.member.member_id,
            owner_key: data.group.owner_key,
        });
        closeGroupModal();
        await loadSplitGroups();
        openGroup(data.group.group_id);
    } catch (err) {
        splitStatus("建立群組失敗：" + err.message, true);
    }
}

// ----- 群組管理：改名／刪除（僅建立者，需求②） -----

let editingGroupId = null;   // 改名 Modal 作用中的群組

function openGroupEdit(groupId, currentName) {
    const identity = myIdentity(groupId);
    if (!identity?.owner_key) return;
    editingGroupId = groupId;
    if (!currentName && currentGroupDetail?.group_id === groupId) {
        currentName = currentGroupDetail.name;
    }
    document.getElementById("group-edit-name").value = currentName || "";
    document.getElementById("group-edit-status").textContent = "";
    document.getElementById("group-edit-modal").style.display = "flex";
    document.getElementById("group-edit-name").focus();
}

function closeGroupEditModal() {
    document.getElementById("group-edit-modal").style.display = "none";
    editingGroupId = null;
}

async function handleGroupRename(e) {
    e.preventDefault();
    const status = document.getElementById("group-edit-status");
    const input = document.getElementById("group-edit-name");
    const groupId = editingGroupId;
    if (!groupId) return;
    const identity = myIdentity(groupId);
    if (!identity?.owner_key) {
        status.textContent = "無權限：僅建立者可改名。";
        return;
    }

    try {
        const res = await fetch(`${API_BASE}/groups/${groupId}`, {
            method: "PUT",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({
                name: input.value.trim(),
                owner_key: identity.owner_key,
            }),
        });
        const data = await res.json();
        if (!res.ok) throw new Error(data.error || "改名失敗");
        closeGroupEditModal();
        if (currentGroupDetail?.group_id === groupId) {
            // 詳情頁開啟中：直接更新標題並重新載入明細
            currentGroupDetail.name = data.group.name;
            renderGroupDetail();
        }
        await loadSplitGroups();
    } catch (err) {
        status.textContent = err.message;
    }
}

async function handleDeleteGroup(groupId) {
    const identity = myIdentity(groupId);
    if (!identity?.owner_key) return;
    if (!confirm("確定要刪除此群組？\n群組的成員與所有共同支出紀錄將一併刪除，無法復原。")) {
        return;
    }
    try {
        const res = await fetch(
            `${API_BASE}/groups/${groupId}?owner_key=${encodeURIComponent(identity.owner_key)}`,
            { method: "DELETE" });
        const data = await res.json();
        if (!res.ok) throw new Error(data.error || "刪除失敗");
        // 清除本地身分紀錄，避免殘留
        const store = splitIdentities();
        delete store[groupId];
        localStorage.setItem("splitIdentities", JSON.stringify(store));
        // 若正開啟著被刪的群組，返回列表頁
        if (currentGroupId === groupId) {
            currentGroupId = null;
            currentGroupDetail = null;
            showGroupList();
        }
        await loadSplitGroups();
    } catch (err) {
        splitStatus("刪除群組失敗：" + err.message, true);
    }
}

// ----- 群組詳情 -----

async function openGroup(groupId) {
    const identity = myIdentity(groupId);
    if (!identity) {
        splitStatus("你尚未加入此群組，請先透過好友的邀請連結加入。", true);
        return;
    }

    try {
        const qs = identity.owner_key
            ? `?owner_key=${encodeURIComponent(identity.owner_key)}` : "";
        const res = await fetch(`${API_BASE}/groups/${groupId}${qs}`);
        if (!res.ok) throw new Error("群組不存在");
        currentGroupDetail = await res.json();
        currentGroupId = groupId;

        document.getElementById("split-list-view").style.display = "none";
        document.getElementById("split-detail-view").style.display = "block";
        renderGroupDetail();
    } catch (err) {
        splitStatus("載入群組失敗：" + err.message, true);
    }
}

function memberName(memberId) {
    const m = (currentGroupDetail?.members || [])
        .find(m => m.member_id === memberId);
    return m ? m.name : memberId;
}

function renderGroupDetail() {
    const d = currentGroupDetail;
    if (!d) return;
    const identity = myIdentity(currentGroupId);
    document.getElementById("detail-status").textContent = "";

    document.getElementById("detail-group-name").textContent =
        d.name + (d.is_owner ? "（建立者）" : "");

    // 需求②：僅建立者可見改名／刪除按鈕
    const isOwnerLocal = Boolean(identity && identity.owner_key);
    document.getElementById("btn-detail-rename").style.display =
        isOwnerLocal ? "inline-block" : "none";
    document.getElementById("btn-detail-delete").style.display =
        isOwnerLocal ? "inline-block" : "none";

    // 分享連結：僅建立者可見
    const shareBox = document.getElementById("share-box");
    if (d.token) {
        const link = `${window.location.origin}/join/${d.token}`;
        document.getElementById("share-link").value = link;
        shareBox.style.display = "block";
    } else {
        shareBox.style.display = "none";
    }

    // 成員 chips（建立者加特別標記）
    document.getElementById("detail-members").innerHTML = d.members.map(m => {
        const isOwner = m.member_id === d.owner_member_id;
        const isMe = identity && m.member_id === identity.member_id;
        const cls = isMe ? "chip chip-me" : (isOwner ? "chip chip-owner" : "chip");
        const label = m.name + (isOwner ? " 👑" : "") + (isMe ? "（你）" : "");
        return `<span class="${cls}">${escapeHtml(label)}</span>`;
    }).join("");

    // 餘額列表：正＝應收（綠）、負＝應付（紅）
    document.getElementById("detail-balances").innerHTML =
        d.members.map(m => {
            const b = d.balances[m.member_id] || 0;
            const cls = b > 0.005 ? "balance-positive"
                      : (b < -0.005 ? "balance-negative" : "");
            const text = b > 0.005 ? `應收 ${fmtNT(b)}`
                       : (b < -0.005 ? `應付 ${fmtNT(-b)}` : "已結清");
            return `<li><span>${escapeHtml(m.name)}</span><span class="${cls}">${text}</span></li>`;
        }).join("");

    // 結算建議：最少筆數轉帳
    const settleEl = document.getElementById("detail-settlements");
    if (!d.settlements.length) {
        settleEl.innerHTML = `<li class="settle-none">所有人已結清，無需轉帳 🎉</li>`;
    } else {
        settleEl.innerHTML = d.settlements.map(s =>
            `<li><span>${escapeHtml(memberName(s.from))}</span>` +
            `<span>→ ${escapeHtml(memberName(s.to))}：${fmtNT(s.amount)}</span></li>`
        ).join("");
    }

    renderExpenseTable();
}

function renderExpenseTable() {
    const d = currentGroupDetail;
    const identity = myIdentity(currentGroupId);
    const tbody = document.getElementById("detail-expenses");
    const emptyEl = document.getElementById("expense-empty");

    if (!d.expenses.length) {
        tbody.innerHTML = "";
        emptyEl.style.display = "block";
        return;
    }
    emptyEl.style.display = "none";

    tbody.innerHTML = d.expenses.map(e => {
        // 刪除權限：建立者（owner_key）或新增者本人
        const canDelete = d.is_owner ||
            (identity && e.created_by === identity.member_id);
        const delBtn = canDelete
            ? `<button class="btn btn-sm btn-delete" onclick="deleteGroupExpense(${e.expense_id})">刪除</button>`
            : "";
        const splitNames = e.splits.map(memberName).join("、");
        // F1：多幣別顯示——原幣別金額＋TWD 折算（後端已附 amount_twd）
        const cur = e.currency || "TWD";
        const amountHtml = cur === "TWD"
            ? fmtNT(e.amount)
            : `${e.amount.toLocaleString("zh-TW", { minimumFractionDigits: 2 })} ${cur}`
                + `<div class="amount-twd">≈ ${fmtNT(e.amount_twd != null ? e.amount_twd : e.amount)}</div>`;
        return `
            <tr>
                <td>${e.date}</td>
                <td>${escapeHtml(e.category)}</td>
                <td class="amount-cell type-expense">${amountHtml}</td>
                <td>${escapeHtml(memberName(e.payer_id))}</td>
                <td>${escapeHtml(splitNames)}</td>
                <td>${escapeHtml(e.note)}</td>
                <td>${delBtn}</td>
            </tr>`;
    }).join("");
}

// ----- 新增支出 -----

function openExpenseModal() {
    const d = currentGroupDetail;
    if (!d) return;
    const form = document.getElementById("expense-form");
    form.reset();
    hideSplitAiPreview();
    setSplitAiStatus("", "");
    document.getElementById("expense-error").textContent = "";
    document.getElementById("expense-date").value =
        new Date().toISOString().slice(0, 10);

    // 付款人下拉選單
    document.getElementById("expense-payer").innerHTML = d.members.map(m =>
        `<option value="${m.member_id}">${escapeHtml(m.name)}</option>`).join("");

    // 分攤成員勾選框（預設全選）
    document.getElementById("expense-split-picker").innerHTML = d.members.map(m => `
        <label class="split-check">
            <input type="checkbox" value="${m.member_id}" checked>
            ${escapeHtml(m.name)}
        </label>`).join("");

    document.getElementById("expense-modal").style.display = "flex";
}

function closeExpenseModal() {
    document.getElementById("expense-modal").style.display = "none";
    hideSplitAiPreview();
}

function setSplitChecks(checked) {
    document.querySelectorAll("#expense-split-picker input")
        .forEach(cb => { cb.checked = checked; });
}

async function handleAddExpense(e) {
    e.preventDefault();
    const identity = myIdentity(currentGroupId);
    if (!identity || !currentGroupId) return;

    const splitIds = Array.from(
        document.querySelectorAll("#expense-split-picker input:checked")
    ).map(cb => cb.value);

    const payload = {
        date: document.getElementById("expense-date").value,
        category: document.getElementById("expense-category").value.trim(),
        amount: parseFloat(document.getElementById("expense-amount").value),
        currency: document.getElementById("expense-currency").value,
        payer_id: document.getElementById("expense-payer").value,
        split_ids: splitIds,
        note: document.getElementById("expense-note").value.trim(),
        member_id: identity.member_id,
    };

    try {
        const res = await fetch(`${API_BASE}/groups/${currentGroupId}/expenses`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify(payload),
        });
        const data = await res.json();
        if (!res.ok) throw new Error(data.error || "新增失敗");
        closeExpenseModal();
        await openGroup(currentGroupId);   // 重新載入詳情以更新餘額
    } catch (err) {
        document.getElementById("expense-error").textContent = err.message;
    }
}

// ----- 分帳 AI 智能記帳（與帳目列表相同流程：解析 → 預覽 → 確認新增） -----

// 目前預覽中的分帳批量解析結果（確認新增前暫存於前端）
let splitBatchRecords = [];
let splitBatchSkipped = 0;

async function handleSplitAiParse() {
    const identity = myIdentity(currentGroupId);
    if (!identity || !currentGroupId) return;

    const input = document.getElementById("split-ai-input");
    const btn = document.getElementById("btn-split-ai-parse");
    const text = input.value.trim();
    if (!text) {
        setSplitAiStatus("請輸入記帳內容，例如：「小華付午餐350、小明付計程車200」（單行可多筆、可多行批量）。", "error");
        return;
    }

    btn.disabled = true;
    hideSplitAiPreview();
    setSplitAiStatus("AI 解析中…（推理模型約需數秒至數十秒）", "loading");

    try {
        const resp = await fetch(`${API_BASE}/groups/${currentGroupId}/ai-parse`, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify({ text }),
        });
        const data = await resp.json();
        if (!resp.ok || !data.ok) {
            throw new Error(data.error || "AI 解析失敗");
        }
        showSplitAiPreview(data.records || [], data.skipped || 0);
        input.value = "";
    } catch (err) {
        setSplitAiStatus(err.message + "，或改用手動輸入。", "error");
    } finally {
        btn.disabled = false;
    }
}

// 顯示批量解析預覽清單：可刪除單筆，確認後批次新增
function showSplitAiPreview(records, skipped) {
    splitBatchRecords = records.map(r => ({ ...r }));
    splitBatchSkipped = skipped || 0;
    renderSplitAiPreview();
    document.getElementById("split-ai-preview").style.display = "block";
    setSplitAiStatus("", "");
}

function hideSplitAiPreview() {
    splitBatchRecords = [];
    splitBatchSkipped = 0;
    const box = document.getElementById("split-ai-preview");
    if (!box) return;
    box.innerHTML = "";
    box.style.display = "none";
}

function renderSplitAiPreview() {
    const box = document.getElementById("split-ai-preview");

    let html = `<div class="ai-preview-head">解析出 ${splitBatchRecords.length} 筆支出`;
    if (splitBatchSkipped > 0) {
        html += `（另有 ${splitBatchSkipped} 筆無法解析，已跳過）`;
    }
    html += "，確認無誤後按「確認新增」：";
    html += `</div><div class="ai-preview-list">`;
    splitBatchRecords.forEach((rec, idx) => {
        const noteText = rec.note ? "｜" + escapeHtml(rec.note) : "";
        html += `<div class="ai-preview-item">
            <span class="ai-preview-info">${rec.date}｜${escapeHtml(rec.category)}｜${fmtNT(rec.amount)}｜付款人：${escapeHtml(rec.payer_name || "")}${noteText}</span>
            <button type="button" class="ai-preview-del" data-idx="${idx}" title="刪除這筆">×</button>
        </div>`;
    });
    html += `</div>
        <button type="button" class="btn btn-primary btn-batch-confirm" id="btn-split-batch-confirm">確認新增（${splitBatchRecords.length} 筆，全員平均分攤）</button>`;

    box.innerHTML = html;

    box.querySelectorAll(".ai-preview-del").forEach(btn => {
        btn.addEventListener("click", () => {
            splitBatchRecords.splice(Number(btn.dataset.idx), 1);
            if (splitBatchRecords.length === 0) hideSplitAiPreview();
            else renderSplitAiPreview();
        });
    });
    document.getElementById("btn-split-batch-confirm").addEventListener("click", confirmSplitAiBatch);
}

// 批次新增：逐筆 POST /api/groups/<gid>/expenses，全成功即關閉 Modal 並刷新詳情
async function confirmSplitAiBatch() {
    if (splitBatchRecords.length === 0) return;
    const identity = myIdentity(currentGroupId);
    if (!identity || !currentGroupId) return;

    const btn = document.getElementById("btn-split-batch-confirm");
    btn.disabled = true;

    // 預設全員平均拆分（與手動新增 Modal 的預設行為一致）
    const allMemberIds = (currentGroupDetail?.members || []).map(m => m.member_id);

    const total = splitBatchRecords.length;
    let ok = 0, fail = 0;
    for (const rec of splitBatchRecords) {
        try {
            const resp = await fetch(`${API_BASE}/groups/${currentGroupId}/expenses`, {
                method: "POST",
                headers: { "Content-Type": "application/json" },
                body: JSON.stringify({
                    date: rec.date,
                    category: rec.category,
                    amount: rec.amount,
                    note: rec.note,
                    payer_id: rec.payer_id,
                    split_ids: allMemberIds,
                    member_id: identity.member_id,
                }),
            });
            if (resp.ok) ok++; else fail++;
        } catch (err) {
            fail++;
        }
        setSplitAiStatus(`新增中…（${ok + fail}/${total}）`, "loading");
    }

    if (fail === 0) {
        hideSplitAiPreview();
        closeExpenseModal();
        await openGroup(currentGroupId);   // 重新載入詳情以更新餘額
    } else {
        // 失敗的筆數保留在預覽清單中，可修正後重試
        setSplitAiStatus(`新增完成：成功 ${ok} 筆、失敗 ${fail} 筆，失敗的已保留在清單中可重試。`, "error");
        splitBatchRecords = splitBatchRecords.slice(ok);
        renderSplitAiPreview();
    }
}

function setSplitAiStatus(msg, kind) {
    const el = document.getElementById("split-ai-status");
    el.textContent = msg;
    el.className = "ai-status" + (kind ? " ai-" + kind : "");
}

// ----- 刪除支出 -----

async function deleteGroupExpense(expenseId) {
    if (!confirm("確定要刪除這筆共同支出？")) return;
    const identity = myIdentity(currentGroupId);
    if (!identity) return;

    // 建立者用 owner_key 刪（可刪任何人的），本人用 member_id 刪自己的
    const qs = identity.owner_key
        ? `owner_key=${encodeURIComponent(identity.owner_key)}`
        : `member_id=${encodeURIComponent(identity.member_id)}`;
    try {
        const res = await fetch(
            `${API_BASE}/groups/${currentGroupId}/expenses/${expenseId}?${qs}`,
            { method: "DELETE" });
        const data = await res.json();
        if (!res.ok) throw new Error(data.error || "刪除失敗");
        await openGroup(currentGroupId);
    } catch (err) {
        alert("刪除失敗：" + err.message);
    }
}

// ----- 複製分享連結 -----

async function copyShareLink() {
    const input = document.getElementById("share-link");
    const btn = document.getElementById("btn-copy-link");
    try {
        await navigator.clipboard.writeText(input.value);
        btn.textContent = "已複製！";
        setTimeout(() => { btn.textContent = "複製"; }, 1500);
    } catch (e) {
        input.select();
        document.execCommand("copy");
        btn.textContent = "已複製！";
        setTimeout(() => { btn.textContent = "複製"; }, 1500);
    }
}

// ======================================================================
// PWA：Service Worker 註冊與安裝提示
// ======================================================================

// 註冊 Service Worker（僅在安全情境：HTTPS 或 localhost）
if ("serviceWorker" in navigator
        && (location.protocol === "https:" || location.hostname === "localhost"
            || location.hostname === "127.0.0.1")) {
    window.addEventListener("load", () => {
        navigator.serviceWorker.register("/sw.js").catch((err) => {
            console.warn("Service Worker 註冊失敗：", err);
        });
    });
}

// 安裝提示：瀏覽器觸發 beforeinstallprompt 時顯示「安裝 App」按鈕
// （iOS Safari 不支援此事件，使用者需手動加入主畫面）
let installPromptEvent = null;

window.addEventListener("beforeinstallprompt", (e) => {
    e.preventDefault();               // 阻止瀏覽器自帶提示，改由自己的按鈕觸發
    installPromptEvent = e;
    const btn = document.getElementById("btn-install");
    if (btn) btn.style.display = "";
});

// 已安裝（standalone 模式）時隱藏按鈕
window.addEventListener("appinstalled", () => {
    installPromptEvent = null;
    const btn = document.getElementById("btn-install");
    if (btn) btn.style.display = "none";
});

document.addEventListener("DOMContentLoaded", () => {
    const btn = document.getElementById("btn-install");
    if (!btn) return;
    // 事件可能早於 DOM 就緒觸發，補一次顯示檢查
    if (installPromptEvent) btn.style.display = "";
    btn.addEventListener("click", async () => {
        if (!installPromptEvent) return;
        installPromptEvent.prompt();
        const choice = await installPromptEvent.userChoice;
        if (choice.outcome === "accepted") {
            btn.style.display = "none";
        }
        installPromptEvent = null;
    });
});
