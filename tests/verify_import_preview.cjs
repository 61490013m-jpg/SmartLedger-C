// 臨時驗證：確認 renderImportPreview 字串組建路徑不再拋出
// html.push is not a function（自 app.js 抽出函式原始碼＋樁函式執行）
const fs = require("fs");
const path = require("path");
const src = fs.readFileSync(
    path.join(__dirname, "..", "web", "static", "app.js"), "utf8");

function extract(name) {
    const start = src.indexOf(`function ${name}(`);
    if (start < 0) throw new Error(`找不到 ${name}`);
    let depth = 0, i = src.indexOf("{", start);
    const from = i;
    for (; i < src.length; i++) {
        if (src[i] === "{") depth++;
        else if (src[i] === "}") { depth--; if (depth === 0) break; }
    }
    return src.slice(start, i + 1);
}

// 樁：最小 DOM（escapeHtml 需要 createElement 的 textContent→innerHTML 行為）
const elements = {};
function fakeEl(id) {
    if (!elements[id]) elements[id] = {
        id, style: {}, innerHTML: "",
        addEventListener() {}, textContent: "",
    };
    return elements[id];
}
global.document = {
    getElementById: fakeEl,
    createElement: () => {
        let t = "";
        return {
            set textContent(v) { t = String(v); },
            get innerHTML() {
                return t.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                        .replace(/>/g, "&gt;");
            },
        };
    },
};
global.confirmImport = () => {};

const code = extract("escapeHtml") + "\n" + extract("renderImportPreview");
eval(code);

// 情境 1：超過 20 筆（觸發「另有 N 筆未顯示」push 路徑）＋有錯誤列
const records = Array.from({ length: 25 }, (_, i) => ({
    date: "2026-12-01", type: i % 2, category: "飲食",
    amount: 100 + i, currency: "TWD", note: `筆記${i}`,
}));
renderImportPreview("test.csv", {
    records, valid_count: 25, error_count: 2,
    errors: ["第 3 列：金額非法"],
});
const out = fakeEl("import-preview").innerHTML;
if (!out.includes("test.csv") || !out.includes("25 筆")
        || !out.includes("另有 5 筆未顯示") || !out.includes("錯誤範例")
        || !out.includes("確認匯入 25 筆")) {
    console.error("❌ 預覽內容不完整:", out.slice(0, 200));
    process.exit(1);
}

// 情境 2：無錯誤、少於 20 筆
renderImportPreview("small.csv", { records: records.slice(0, 3), valid_count: 3, error_count: 0 });
if (!fakeEl("import-preview").innerHTML.includes("確認匯入 3 筆")) {
    console.error("❌ 小檔案預覽失敗");
    process.exit(1);
}

console.log("renderImportPreview 驗證通過 ✅");
