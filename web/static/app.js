/* ===== SmartLedger-C Web 前端邏輯 ===== */

const API_BASE = "/api";

// 分類顏色（對應 Chart.js）
const CATEGORY_COLORS = {
    "飲食": "#ef4444",
    "交通": "#3b82f6",
    "娛樂": "#a855f7",
    "居住": "#f59e0b",
    "醫療": "#10b981",
    "購物": "#ec4899",
    "薪資": "#22c55e",
    "其他": "#6b7280",
};

// 預設分類（與 C 版 k_default_categories 一致，供重設使用）
const DEFAULT_CATEGORIES = ["飲食", "交通", "娛樂", "居住", "醫療", "購物", "薪資", "其他"];

let allRecords = [];
let categories = [];
let chartInstance = null;
let autoRefreshTimer = null;

// ----------------------------------------------------------------------
// 初始化
// ----------------------------------------------------------------------

document.addEventListener("DOMContentLoaded", () => {
    refreshAll();

    // 綁定事件：帳目
    document.getElementById("btn-add").addEventListener("click", () => openModal());
    document.getElementById("btn-modal-close").addEventListener("click", closeModal);
    document.getElementById("btn-cancel").addEventListener("click", closeModal);
    document.getElementById("record-form").addEventListener("submit", handleSubmit);
    document.getElementById("search-input").addEventListener("input", renderTable);
    document.getElementById("budget-input").addEventListener("input", updateBudgetWarning);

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

    // 綁定事件：自動更新
    document.getElementById("btn-auto-refresh").addEventListener("click", toggleAutoRefresh);
    document.getElementById("btn-refresh-now").addEventListener("click", refreshAll);

    // 點擊 modal 外部關閉
    document.getElementById("record-modal").addEventListener("click", (e) => {
        if (e.target.id === "record-modal") closeModal();
    });
});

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
}

// ----------------------------------------------------------------------
// API 呼叫
// ----------------------------------------------------------------------

async function refreshAll() {
    await Promise.allSettled([
        loadRecords(),
        loadStats(),
        loadCategories(),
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
    try {
        const res = await fetch(`${API_BASE}/stats`);
        const stats = await res.json();
        updateDashboard(stats);
        renderChart(stats);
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
        const res = await fetch(`${API_BASE}/categories`);
        categories = await res.json();
        renderCategoryOptions();
        renderCategoryList();
    } catch (err) {
        console.error("載入分類失敗：", err);
    }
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
        ? `🟢 自動更新：每 5 秒（最後更新 ${now}）`
        : `⏸ 自動更新：關閉（最後更新 ${now}）`;
}

// ----------------------------------------------------------------------
// 渲染：帳目列表
// ----------------------------------------------------------------------

function renderTable() {
    const keyword = document.getElementById("search-input").value.trim().toLowerCase();
    const tbody = document.getElementById("records-body");
    const emptyState = document.getElementById("empty-state");

    let filtered = allRecords;
    if (keyword) {
        filtered = allRecords.filter(r =>
            r.category.toLowerCase().includes(keyword) ||
            r.note.toLowerCase().includes(keyword) ||
            r.date.includes(keyword)
        );
    }

    if (filtered.length === 0) {
        tbody.innerHTML = "";
        emptyState.style.display = "block";
        return;
    }
    emptyState.style.display = "none";

    tbody.innerHTML = filtered.map(r => `
        <tr>
            <td>${r.id}</td>
            <td>${r.date}</td>
            <td class="${r.type === 1 ? 'type-income' : 'type-expense'}">
                ${r.type === 1 ? '收入' : '支出'}
            </td>
            <td>${escapeHtml(r.category)}</td>
            <td class="amount-cell ${r.type === 1 ? 'type-income' : 'type-expense'}">
                ${r.type === 1 ? '+' : '-'}NT$ ${r.amount.toLocaleString('zh-TW', {minimumFractionDigits: 2})}
            </td>
            <td>${escapeHtml(r.note)}</td>
            <td>
                <button class="btn btn-sm btn-edit" onclick="editRecord(${r.id})">編輯</button>
                <button class="btn btn-sm btn-delete" onclick="deleteRecord(${r.id})">刪除</button>
            </td>
        </tr>
    `).join("");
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

function renderChart(stats) {
    const ctx = document.getElementById("category-chart").getContext("2d");

    if (chartInstance) {
        chartInstance.destroy();
    }

    const cats = stats.by_category.map(c => c.category);
    const amounts = stats.by_category.map(c => c.amount);
    const colors = cats.map(c => CATEGORY_COLORS[c] || "#6b7280");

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
                    labels: { color: "#e5e7eb", padding: 15 },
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

function updateBudgetWarning() {
    const budget = parseFloat(document.getElementById("budget-input").value);
    const warningEl = document.getElementById("budget-warning");

    if (!budget || budget <= 0) {
        warningEl.style.display = "none";
        return;
    }

    const spent = allRecords
        .filter(r => r.type !== 1)
        .reduce((sum, r) => sum + r.amount, 0);
    const ratio = spent / budget;

    warningEl.style.display = "block";
    if (ratio >= 1.0) {
        warningEl.className = "budget-warning danger";
        warningEl.textContent = `⚠ 已超支！支出 NT$ ${spent.toLocaleString()} 已達預算 ${(ratio * 100).toFixed(0)}%`;
    } else if (ratio >= 0.8) {
        warningEl.className = "budget-warning warning";
        warningEl.textContent = `⚠ 注意！支出已達預算 ${(ratio * 100).toFixed(0)}%，請留意。`;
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

    tbody.innerHTML = stats.map(s => `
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
        .map(c => `<option value="${escapeHtml(c)}">${escapeHtml(c)}</option>`)
        .join("");
    // 保留原本選取的分類（若仍存在）
    if (categories.includes(current)) {
        select.value = current;
    }
}

function renderCategoryList() {
    const ul = document.getElementById("category-list");
    ul.innerHTML = categories.map(c => `
        <li class="category-item">
            <span class="category-dot" style="background:${CATEGORY_COLORS[c] || "#6b7280"}"></span>
            ${escapeHtml(c)}
            <button class="btn btn-sm btn-delete"
                    onclick="deleteCategory('${escapeHtml(c).replace(/'/g, "\\'")}')"
                    ${categories.length <= 1 ? "disabled" : ""}>刪除</button>
        </li>
    `).join("");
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
            body: JSON.stringify({ name: name }),
        });
        if (res.ok) {
            const data = await res.json();
            categories = data.categories;
            renderCategoryOptions();
            renderCategoryList();
            input.value = "";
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
// Modal 控制
// ----------------------------------------------------------------------

function openModal(record = null) {
    const modal = document.getElementById("record-modal");
    const title = document.getElementById("modal-title");
    const form = document.getElementById("record-form");

    form.reset();
    document.getElementById("form-id").value = "";

    if (record) {
        title.textContent = "編輯帳目";
        document.getElementById("form-id").value = record.id;
        document.getElementById("form-date").value = record.date;
        document.querySelector(`input[name="form-type"][value="${record.type}"]`).checked = true;
        document.getElementById("form-category").value = record.category;
        document.getElementById("form-amount").value = record.amount;
        document.getElementById("form-note").value = record.note;
    } else {
        title.textContent = "新增帳目";
        // 預設日期為今天
        document.getElementById("form-date").value = new Date().toISOString().split("T")[0];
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
        note: document.getElementById("form-note").value,
    };

    if (id) {
        saveRecord(record, parseInt(id));
    } else {
        saveRecord(record, null);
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