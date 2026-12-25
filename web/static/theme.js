/* ===== 主題套用（<head> 同步載入，避免深色模式閃白） =====
   優先讀取 localStorage 的使用者選擇，否則跟隨系統 prefers-color-scheme。 */
(function () {
    var saved = localStorage.getItem("theme");
    var dark = saved ? saved === "dark"
        : window.matchMedia("(prefers-color-scheme: dark)").matches;
    document.documentElement.setAttribute("data-theme", dark ? "dark" : "light");
    var meta = document.querySelector('meta[name="theme-color"]');
    if (meta) meta.content = dark ? "#000000" : "#0a84ff";
})();