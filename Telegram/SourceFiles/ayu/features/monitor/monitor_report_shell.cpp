// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/monitor/monitor_report_shell.h"

namespace AyuFeatures::Monitor {
namespace {

const QString &ShellHtml() {
	static const auto result = [] {
		auto html = QString();
		html.reserve(128 * 1024);
		html += uR"AYUHTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>Monitor Report</title><style>
:root{
  --bg-layout:#f5f5f5;--bg-container:#fff;--bg-subtle:#fafafa;--bg-hover:rgba(0,0,0,.04);
  --ink-1:rgba(0,0,0,.88);--ink-2:rgba(0,0,0,.65);--ink-3:rgba(0,0,0,.56);--ink-4:rgba(0,0,0,.35);
  --border:#d9d9d9;--border-soft:#f0f0f0;
  --primary:#1677ff;--primary-hover:#4096ff;--primary-active:#0958d9;--primary-bg:#e6f4ff;--primary-border:#91caff;
  --error:#ff4d4f;--error-text:#cf1322;--error-bg:#fff2f0;--error-border:#ffccc7;
  --warn:#fa8c16;--warn-text:#d46b08;--warn-bg:#fff7e6;--warn-border:#ffd591;
  --shadow-card:0 1px 2px 0 rgba(0,0,0,.03),0 1px 6px -1px rgba(0,0,0,.02),0 2px 4px 0 rgba(0,0,0,.02);
  --shadow-popup:0 6px 16px 0 rgba(0,0,0,.08),0 3px 6px -4px rgba(0,0,0,.12),0 9px 28px 8px rgba(0,0,0,.05);
  --r-sm:4px;--r-md:6px;--r-lg:8px;
  --ease:cubic-bezier(.645,.045,.355,1);
  --font-sans:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,"Noto Sans",sans-serif;
  --font-mono:"SFMono-Regular",Consolas,"Liberation Mono",Menlo,Courier,monospace;
}
*,*::before,*::after{box-sizing:border-box}
html{background:var(--bg-layout);color:var(--ink-1);font:400 14px/1.5714 var(--font-sans);-webkit-font-smoothing:antialiased}
body{margin:0;min-height:100vh}
button,input,select{font:inherit;color:inherit}
:where(a,button,input,select):focus-visible{outline:2px solid var(--primary);outline-offset:2px}
.topbar{background:var(--bg-container);border-bottom:1px solid var(--border-soft)}
.topbar-inner{max-width:1360px;margin:0 auto;padding:16px 24px 14px;display:flex;align-items:center;justify-content:space-between;gap:16px;flex-wrap:wrap}
.brand{display:flex;align-items:center;gap:12px;min-width:0}
.brand-icon{width:36px;height:36px;border-radius:var(--r-lg);background:var(--primary-bg);color:var(--primary);display:grid;place-items:center;flex-shrink:0}
.brand h1{margin:0;font-size:20px;font-weight:600;line-height:28px;letter-spacing:-.01em}
.brand-meta{margin:2px 0 0;font-size:12px;line-height:20px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.brand-meta span{white-space:nowrap}
.seg{display:inline-flex;align-items:center;padding:3px;background:var(--bg-hover);border-radius:var(--r-md);gap:2px;flex-wrap:wrap}
.seg-btn{appearance:none;border:0;background:transparent;border-radius:var(--r-sm);padding:4px 10px;height:28px;display:inline-flex;align-items:center;gap:6px;font-size:13px;color:var(--ink-2);cursor:pointer;transition:color .15s var(--ease),background-color .15s var(--ease),box-shadow .15s var(--ease);white-space:nowrap}
.seg-btn:hover:not([aria-pressed="true"]){color:var(--ink-1);background:var(--bg-hover)}
.seg-btn[aria-pressed="true"]{background:var(--bg-container);color:var(--ink-1);font-weight:600;box-shadow:0 1px 2px rgba(0,0,0,.08)}
.seg-dot{width:6px;height:6px;border-radius:999px;flex-shrink:0}
.seg-dot.del{background:var(--error)}.seg-dot.rep{background:var(--warn)}.seg-dot.dup{background:var(--ink-3)}.seg-dot.fail{background:var(--error-text)}
.seg-cnt{font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.seg-btn[aria-pressed="true"] .seg-cnt{color:var(--primary)}
.toolbar-wrap{position:sticky;top:0;z-index:20;background:rgba(255,255,255,.94);backdrop-filter:blur(8px);border-bottom:1px solid var(--border-soft)}
.toolbar{max-width:1360px;margin:0 auto;padding:10px 24px;display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.search-box{position:relative;flex:1 1 240px;min-width:180px;display:flex;align-items:center}
.search-icon{position:absolute;left:10px;color:var(--ink-3);pointer-events:none}
.ctrl{height:32px;border:1px solid var(--border);border-radius:var(--r-md);background:var(--bg-container);color:var(--ink-1);font-size:13px;transition:border-color .15s var(--ease),box-shadow .15s var(--ease)}
.ctrl:hover{border-color:var(--primary-hover)}
.ctrl:focus{outline:none;border-color:var(--primary);box-shadow:0 0 0 2px rgba(22,119,255,.16)}
.search-input{width:100%;padding:4px 30px 4px 32px}
.search-input::placeholder{color:var(--ink-4)}
.search-input::-webkit-search-cancel-button{-webkit-appearance:none}
.search-clear{position:absolute;right:6px;width:20px;height:20px;border:0;border-radius:999px;background:rgba(0,0,0,.08);color:var(--ink-2);display:grid;place-items:center;cursor:pointer;padding:0}
.search-clear:hover{background:rgba(0,0,0,.16);color:var(--ink-1)}
.search-clear[hidden]{display:none}

.select-ctrl{padding:0 28px 0 10px;max-width:210px;cursor:pointer;appearance:none;background-image:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='12' height='12' viewBox='0 0 24 24' fill='none' stroke='rgba(0,0,0,0.45)' stroke-width='2' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='m6 9 6 6 6-6'/%3E%3C/svg%3E");background-repeat:no-repeat;background-position:right 9px center;text-overflow:ellipsis}
.sider-toggle{height:32px;padding:0 10px;border:1px solid var(--border);border-radius:var(--r-md);background:var(--bg-container);color:var(--ink-2);display:inline-flex;align-items:center;gap:6px;cursor:pointer;font-size:13px;white-space:nowrap;transition:border-color .15s var(--ease),color .15s var(--ease)}
.sider-toggle:hover{border-color:var(--primary-hover);color:var(--primary)}
.scope-chip{display:inline-flex;align-items:center;gap:6px;height:26px;padding:0 8px 0 10px;background:var(--primary-bg);border:1px solid var(--primary-border);border-radius:var(--r-sm);color:var(--primary-active);font-size:12px;max-width:280px}
.scope-chip[hidden]{display:none}
.scope-chip span{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.scope-chip button{border:0;background:transparent;color:inherit;cursor:pointer;padding:0 2px;line-height:1;font-size:14px}
.toolbar-right{margin-left:auto;display:flex;align-items:center;gap:8px}
.result-count{font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums;white-space:nowrap}
)AYUHTML"_q;
		html += uR"AYUHTML(.btn-link{border:0;background:transparent;color:var(--primary);padding:4px 6px;border-radius:var(--r-sm);cursor:pointer;font-size:13px}
.btn-link:hover{color:var(--primary-hover);background:var(--primary-bg)}
.btn-link[hidden]{display:none}
.shell{max-width:1360px;margin:0 auto;padding:18px 24px 72px;display:flex;align-items:flex-start;gap:20px}
.sider{width:288px;flex-shrink:0;position:sticky;top:62px;max-height:calc(100vh - 80px);display:flex;flex-direction:column;background:var(--bg-container);border:1px solid var(--border-soft);border-radius:var(--r-lg);box-shadow:var(--shadow-card);overflow:hidden}
body.sider-collapsed .sider{display:none}
.sider-head{padding:10px 12px;border-bottom:1px solid var(--border-soft);display:flex;flex-direction:column;gap:8px}
.sider-title-row{display:flex;align-items:center;justify-content:space-between;gap:8px}
.sider-tabs{display:flex;flex:1;align-items:center;gap:2px;background:rgba(0,0,0,.04);border-radius:var(--r-md);padding:3px}
.sider-tab{appearance:none;border:0;background:transparent;border-radius:var(--r-sm);height:28px;padding:0 8px;font-size:13px;color:var(--ink-2);cursor:pointer;display:inline-flex;align-items:center;justify-content:center;gap:6px;flex:1;position:relative;transition:color .15s var(--ease),background-color .15s var(--ease),box-shadow .15s var(--ease)}
.sider-tab:hover:not([aria-selected="true"]){color:var(--ink-1);background:var(--bg-hover)}
.sider-tab[aria-selected="true"]{background:var(--bg-container);color:var(--ink-1);font-weight:600;box-shadow:0 1px 2px rgba(0,0,0,.08)}
.sider-tab .tab-cnt{font-size:11px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.sider-tab[aria-selected="true"] .tab-cnt{color:var(--primary)}
.sider-tab.has-filter::after{content:"";position:absolute;top:6px;right:7px;width:6px;height:6px;border-radius:99px;background:var(--primary)}
.sider-close{display:none;border:0;background:transparent;color:var(--ink-3);cursor:pointer;padding:2px 6px;border-radius:var(--r-sm)}
.sider-filter{width:100%;height:28px;padding:2px 8px;border:1px solid var(--border);border-radius:var(--r-sm);font-size:12px;background:var(--bg-subtle)}
.sider-filter:focus{outline:none;border-color:var(--primary);background:var(--bg-container)}
.tree{overflow-y:auto;padding:6px;scrollbar-width:thin}
.tree-item{display:flex;align-items:center;gap:4px;min-height:32px;padding:4px 8px;border-radius:var(--r-md);cursor:pointer;font-size:13px;color:var(--ink-2);transition:background-color .12s var(--ease),color .12s var(--ease);user-select:none}
.tree-item:hover{background:var(--bg-hover);color:var(--ink-1)}
.tree-item:focus-visible{outline:2px solid var(--primary);outline-offset:-2px}
.tree-item.selected{background:var(--primary-bg);color:var(--primary-active);font-weight:600}
.tree-item[hidden],.tree-children[hidden],.tree-group[hidden]{display:none}
.tree-exp{width:20px;height:20px;flex-shrink:0;border:0;background:transparent;border-radius:var(--r-sm);display:grid;place-items:center;color:var(--ink-3);cursor:pointer;padding:0;transition:transform .15s var(--ease)}
.tree-exp:hover{background:rgba(0,0,0,.06);color:var(--ink-1)}
.tree-exp[aria-expanded="true"] svg{transform:rotate(90deg)}
.tree-spacer{width:20px;flex-shrink:0}
.tree-label{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.tree-badges{display:inline-flex;align-items:center;gap:5px;flex-shrink:0;font-size:11px;font-variant-numeric:tabular-nums}
.tree-del{color:var(--error-text);background:var(--error-bg);padding:0 5px;border-radius:99px;line-height:16px}
.tree-cnt{color:var(--ink-3)}
.tree-item.selected .tree-cnt{color:var(--primary)}
.tree-children{padding-left:18px;margin:2px 0 4px}
.tree-sub-item{min-height:28px;padding:3px 8px;font-size:12px}
.tree-kind{flex-shrink:0;font-size:10px;line-height:15px;padding:0 4px;border-radius:3px;background:rgba(0,0,0,.05);color:var(--ink-3);font-family:var(--font-mono)}
.tree-kind.post{background:#fff7e6;color:#d46b08}
.tree-id{flex-shrink:0;font-family:var(--font-mono);font-size:10px;color:var(--ink-3)}
.sender-avatar{width:20px;height:20px;flex-shrink:0;border-radius:999px;background:var(--bg-hover);color:var(--ink-3);display:grid;place-items:center}
.sider-backdrop{display:none}
main#feed{flex:1;min-width:0}
.day-header{display:flex;align-items:center;gap:10px;margin:20px 0 10px;font-size:12px;font-weight:600;color:var(--ink-3);font-variant-numeric:tabular-nums}
.day-header:first-child{margin-top:0}
.day-header::after{content:"";flex:1;height:1px;background:var(--border-soft)}
.day-header[hidden]{display:none}
.group{background:var(--bg-container);border:1px solid var(--border-soft);border-radius:var(--r-lg);box-shadow:var(--shadow-card);padding:16px 20px;margin-bottom:12px;transition:border-color .15s var(--ease),box-shadow .15s var(--ease);content-visibility:auto;contain-intrinsic-size:auto 240px}
.group:hover{border-color:var(--border)}
.group[data-deleted="1"]{box-shadow:var(--shadow-card),inset 3px 0 0 var(--error)}
.group[data-deleted="0"][data-replaced="1"]{box-shadow:var(--shadow-card),inset 3px 0 0 var(--warn)}
.group[hidden]{display:none}

.ghead{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap}
.ghead-left{display:flex;align-items:center;gap:8px;flex-wrap:wrap;min-width:0}
.chat{font-size:15px;font-weight:600;color:var(--ink-1)}
.topic-pill{font-size:12px;color:var(--ink-2);background:var(--bg-hover);border-radius:var(--r-sm);padding:1px 7px;max-width:300px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.topic-pill.post{background:var(--warn-bg);color:var(--warn-text)}
.msgid{font-family:var(--font-mono);font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.sender{font-size:12px;color:var(--ink-2);max-width:180px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;border:0;background:transparent;padding:0;cursor:pointer;text-align:left}
.sender:hover{color:var(--primary)}
)AYUHTML"_q;
		html += uR"AYUHTML(.mtime{font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.ghead-actions{display:flex;align-items:center;gap:8px}
.chat-link{display:inline-flex;align-items:center;gap:4px;font-size:12px;color:var(--primary);text-decoration:none;padding:3px 8px;border-radius:var(--r-sm);transition:background-color .15s var(--ease),color .15s var(--ease)}
.chat-link:hover{background:var(--primary-bg);color:var(--primary-active)}
.cap{margin:10px 0 0;padding:8px 12px;background:var(--bg-subtle);border-left:2px solid var(--border);border-radius:0 var(--r-sm) var(--r-sm) 0;color:var(--ink-2);font-size:13px;line-height:1.55;white-space:pre-wrap;word-break:break-word}
.tag{display:inline-flex;align-items:center;gap:4px;border-radius:var(--r-sm);padding:0 7px;height:22px;font-size:12px;line-height:20px;border:1px solid var(--border);background:var(--bg-subtle);color:var(--ink-2);white-space:nowrap;font-variant-numeric:tabular-nums}
.tag.del{background:var(--error-bg);border-color:var(--error-border);color:var(--error-text)}
.tag.rep{background:var(--warn-bg);border-color:var(--warn-border);color:var(--warn-text)}
.tag.dup{background:rgba(0,0,0,.03);border-color:var(--border);color:var(--ink-2)}
.tag.fail{background:var(--error-bg);border-color:var(--error-border);color:var(--error-text)}
.tag.pend{background:var(--primary-bg);border-color:var(--primary-border);color:var(--primary-active)}
.files{display:grid;grid-template-columns:repeat(auto-fill,minmax(190px,1fr));gap:12px;margin-top:12px}
.file{display:flex;flex-direction:column;border:1px solid var(--border-soft);border-radius:var(--r-lg);overflow:hidden;text-decoration:none;color:inherit;background:var(--bg-container);transition:border-color .15s var(--ease),box-shadow .15s var(--ease)}
.file:hover{border-color:var(--primary-border);box-shadow:0 4px 12px rgba(0,0,0,.06)}
.thumb-wrap{position:relative;width:100%;height:134px;background:var(--bg-layout);overflow:hidden}
.thumb{width:100%;height:100%;object-fit:cover;display:block;transition:transform .25s var(--ease)}
.file:hover .thumb{transform:scale(1.03)}
.thumb-placeholder{width:100%;height:100%;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:6px;color:var(--ink-3);background:linear-gradient(180deg,#fafafa 0%,#f0f2f5 100%)}
.thumb-placeholder span{font-size:11px;font-weight:600;letter-spacing:.04em;text-transform:uppercase;padding:2px 7px;border-radius:var(--r-sm);background:rgba(0,0,0,.05);color:var(--ink-2)}
.ver-pill{position:absolute;top:8px;left:8px;padding:1px 6px;border-radius:var(--r-sm);background:rgba(0,0,0,.65);color:#fff;font-family:var(--font-mono);font-size:11px;line-height:18px;backdrop-filter:blur(4px)}
.fmeta{padding:10px 12px;display:flex;flex-direction:column;gap:6px;flex:1}
.fname{font-size:13px;font-weight:500;line-height:1.4;color:var(--ink-1);overflow:hidden;display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical;overflow-wrap:anywhere;word-break:normal}
.ftags{display:flex;flex-wrap:wrap;gap:4px}
.fsub{margin-top:auto;display:flex;align-items:center;justify-content:space-between;gap:6px;font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.fnote{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.note{margin:12px 0 0;padding:10px 12px;border:1px dashed var(--error-border);background:var(--error-bg);border-radius:var(--r-md);color:var(--error-text);font-size:13px;display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.empty-state{background:var(--bg-container);border:1px solid var(--border-soft);border-radius:var(--r-lg);padding:56px 24px;text-align:center;color:var(--ink-3)}
.empty-state[hidden]{display:none}
.empty-title{margin:12px 0 4px;font-size:15px;font-weight:600;color:var(--ink-1)}
.empty-desc{margin:0 0 16px;font-size:13px}
.btn-default{height:32px;padding:0 15px;border-radius:var(--r-md);border:1px solid var(--border);background:var(--bg-container);color:var(--ink-1);cursor:pointer;transition:border-color .15s var(--ease),color .15s var(--ease)}
.btn-default:hover{border-color:var(--primary-hover);color:var(--primary-hover)}
.btn-primary{height:32px;padding:0 15px;border-radius:var(--r-md);border:1px solid var(--primary);background:var(--primary);color:#fff;cursor:pointer;text-decoration:none;display:inline-flex;align-items:center;gap:6px;transition:background-color .15s var(--ease)}
.btn-primary:hover{background:var(--primary-hover);border-color:var(--primary-hover)}
.back-top{position:fixed;right:24px;bottom:24px;width:40px;height:40px;border-radius:999px;border:1px solid var(--border-soft);background:var(--bg-container);color:var(--ink-2);box-shadow:var(--shadow-popup);display:grid;place-items:center;cursor:pointer;opacity:0;pointer-events:none;transform:translateY(8px);transition:opacity .2s var(--ease),transform .2s var(--ease),color .15s var(--ease)}
.back-top.visible{opacity:1;pointer-events:auto;transform:translateY(0)}
.back-top:hover{color:var(--primary)}

dialog#lightbox{border:0;padding:0;border-radius:var(--r-lg);background:var(--bg-container);color:var(--ink-1);width:min(1040px,94vw);max-height:92vh;box-shadow:var(--shadow-popup);overflow:hidden}
dialog#lightbox[open]{display:flex;flex-direction:column}
dialog#lightbox:modal{overscroll-behavior:contain}
dialog#lightbox::backdrop{background:rgba(0,0,0,.72);backdrop-filter:blur(4px);overflow:hidden;overscroll-behavior:contain}
.lb-head{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:12px 16px;border-bottom:1px solid var(--border-soft)}
.lb-title-wrap{display:flex;align-items:center;gap:8px;min-width:0;flex-wrap:wrap}
.lb-title{margin:0;font-size:15px;font-weight:600;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;max-width:48vw}
.lb-controls{display:flex;align-items:center;gap:6px;flex-shrink:0}
.lb-index{font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums;margin-right:4px}
)AYUHTML"_q;
		html += uR"AYUHTML(.icon-btn{width:32px;height:32px;border-radius:var(--r-md);border:1px solid var(--border);background:var(--bg-container);color:var(--ink-2);display:grid;place-items:center;cursor:pointer;transition:border-color .15s var(--ease),color .15s var(--ease)}
.icon-btn:hover:not(:disabled){border-color:var(--primary-hover);color:var(--primary)}
.icon-btn:disabled{opacity:.4;cursor:not-allowed}
.lb-stage{background:#141416;display:flex;align-items:center;justify-content:center;min-height:280px;max-height:62vh;overflow:hidden;position:relative}
.lb-stage img,.lb-stage video{max-width:100%;max-height:62vh;object-fit:contain;display:block}
.lb-stage audio{width:min(440px,86%)}
.lb-fallback{color:rgba(255,255,255,.85);text-align:center;padding:36px 24px}
.lb-foot{padding:14px 16px;border-top:1px solid var(--border-soft);display:flex;align-items:flex-start;justify-content:space-between;gap:16px;flex-wrap:wrap}
.lb-info{flex:1 1 360px;min-width:0}
.lb-meta{font-size:13px;color:var(--ink-2);display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.lb-cap{margin:6px 0 0;font-size:13px;color:var(--ink-1);line-height:1.5;max-height:66px;overflow-y:auto}
.lb-path-row{margin-top:8px;display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.lb-path{font-family:var(--font-mono);font-size:12px;background:var(--bg-layout);padding:3px 8px;border-radius:var(--r-sm);color:var(--ink-2);word-break:break-all}
.lb-actions{display:flex;align-items:center;gap:8px;flex-shrink:0}
.btn-default-link{height:32px;padding:0 14px;border-radius:var(--r-md);border:1px solid var(--border);background:var(--bg-container);color:var(--ink-1);text-decoration:none;display:inline-flex;align-items:center;gap:6px;font-size:13px;transition:border-color .15s var(--ease),color .15s var(--ease)}
.btn-default-link:hover{border-color:var(--primary-hover);color:var(--primary)}
@media (max-width:960px){
  .sider{display:none}
  body.drawer-open .sider{display:flex;position:fixed;left:0;top:0;bottom:0;width:min(320px,86vw);max-height:none;z-index:40;border-radius:0;box-shadow:var(--shadow-popup)}
  body.drawer-open .sider-backdrop{display:block;position:fixed;inset:0;background:rgba(0,0,0,.45);z-index:39}
  body.drawer-open .sider-close{display:inline-block}
}
@media (max-width:640px){
  .topbar-inner,.toolbar,.shell{padding-left:14px;padding-right:14px}
  .group{padding:14px}
  .files{grid-template-columns:repeat(auto-fill,minmax(152px,1fr));gap:10px}
  .thumb-wrap{height:112px}
  .toolbar-right{width:100%;justify-content:space-between;margin-left:0}
  .select-ctrl{flex:1 1 120px;max-width:none}
}

[hidden]{display:none!important}
.pager{display:flex;align-items:center;justify-content:center;gap:8px;flex-wrap:wrap;margin:16px 0 0;padding:12px 16px;background:var(--bg-container);border:1px solid var(--border-soft);border-radius:var(--r-lg);box-shadow:var(--shadow-card)}
.pager[hidden]{display:none}
.pager-btn{height:32px;min-width:32px;padding:0 10px;border:1px solid var(--border);border-radius:var(--r-md);background:var(--bg-container);color:var(--ink-2);font-size:13px;cursor:pointer;transition:border-color .15s var(--ease),color .15s var(--ease)}
.pager-btn:hover:not(:disabled){border-color:var(--primary-hover);color:var(--primary)}
.pager-btn:disabled{opacity:.4;cursor:not-allowed}
.pager-info{font-size:13px;color:var(--ink-2);font-variant-numeric:tabular-nums;padding:0 4px}
.pager-range{flex-basis:100%;text-align:center;font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.g-tags{display:inline-flex;align-items:center;flex-wrap:wrap;gap:4px}
.thumb-icon{display:grid;place-items:center;width:26px;height:26px;color:var(--ink-3)}
.thumb-icon svg{width:26px;height:26px}
@media (max-width:640px){.pager{gap:6px;padding:10px}.pager-btn{min-width:30px;padding:0 8px}}
</style></head><body>
<header class="topbar"><div class="topbar-inner"><div class="brand"><div class="brand-icon" aria-hidden="true"><svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/><polyline points="7 10 12 15 17 10"/><line x1="12" y1="15" x2="12" y2="3"/></svg></div><div><h1>Monitor Report</h1><p class="brand-meta"><span>Updated <span id="report-updated">—</span></span> &middot; <span id="report-records">—</span> &middot; <span id="report-messages">—</span> &middot; <span id="report-bytes">—</span></p></div></div>
<div class="seg" role="group" aria-label="Filter by status"><button type="button" class="seg-btn" data-filter-status="all" aria-pressed="true">All <span class="seg-cnt" id="cnt-all">0</span></button><button type="button" class="seg-btn" data-filter-status="deleted" aria-pressed="false"><span class="seg-dot del"></span>Deleted <span class="seg-cnt" id="cnt-deleted">0</span></button><button type="button" class="seg-btn" data-filter-status="replaced" aria-pressed="false"><span class="seg-dot rep"></span>Replaced <span class="seg-cnt" id="cnt-replaced">0</span></button><button type="button" class="seg-btn" data-filter-status="duplicate" aria-pressed="false"><span class="seg-dot dup"></span>Duplicate <span class="seg-cnt" id="cnt-duplicate">0</span></button><button type="button" class="seg-btn" data-filter-status="failed" aria-pressed="false"><span class="seg-dot fail"></span>Failed <span class="seg-cnt" id="cnt-failed">0</span></button></div></div></header>

)AYUHTML"_q;
		html += uR"AYUHTML(<div class="toolbar-wrap"><div class="toolbar"><button id="sider-toggle" class="sider-toggle" type="button" aria-label="Toggle conversations tree"><svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><rect x="3" y="3" width="18" height="18" rx="2"/><line x1="9" y1="3" x2="9" y2="21"/></svg><span>Browse</span></button><div id="scope-chip" class="scope-chip" hidden><span id="scope-label"></span><button id="scope-clear" type="button" aria-label="Clear chat scope">&times;</button></div><div id="sender-chip" class="scope-chip" hidden><span id="sender-label"></span><button id="sender-clear" type="button" aria-label="Clear sender filter">&times;</button></div><div class="search-box"><svg class="search-icon" width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/></svg><input id="q" class="ctrl search-input" type="search" aria-label="Search messages, files, captions" placeholder="Search chat, topic, post, #id, file... ( / )"><button id="q-clear" class="search-clear" type="button" aria-label="Clear search" hidden><svg width="10" height="10" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.5" stroke-linecap="round"><path d="M18 6 6 18M6 6l12 12"/></svg></button></div>
<select id="type-filter" class="ctrl select-ctrl" aria-label="Filter by media type"><option value="all">All types</option></select>
<select id="sort-mode" class="ctrl select-ctrl" aria-label="Sort order"><option value="newest">Newest first</option><option value="invisible">Deleted &amp; Replaced first</option><option value="oldest">Oldest first</option></select><div class="toolbar-right"><span id="visible-count" class="result-count">—</span><button id="reset-filters" class="btn-link" type="button" hidden>Reset</button></div></div></div>

<div class="shell"><div id="sider-backdrop" class="sider-backdrop"></div><aside class="sider" aria-label="Browser"><div class="sider-head"><div class="sider-title-row"><div class="sider-tabs" role="group" aria-label="Browser"><button id="tab-chats" class="sider-tab" type="button" aria-pressed="true">Chats <span class="tab-cnt" id="tab-chats-count">0</span></button><button id="tab-senders" class="sider-tab" type="button" aria-pressed="false">Senders <span class="tab-cnt" id="tab-senders-count">0</span></button></div><button id="sider-close" class="sider-close" type="button" aria-label="Close sidebar">&times;</button></div><input id="tree-filter" class="tree-filter sider-filter" type="search" placeholder="Filter chats, topics, posts..." aria-label="Filter browser"></div><div id="tree" class="tree"><div id="chat-pane"></div><div id="sender-pane" hidden></div></div></aside>
<main id="feed"><div id="report-loading" class="empty-state"><p class="empty-title">Loading report data…</p><p class="empty-desc" id="report-loading-desc">0 / 0</p></div><div id="feed-groups"></div><div id="empty-report" class="empty-state" hidden><p class="empty-title" id="empty-report-title">No downloads yet</p><p class="empty-desc" id="empty-report-desc">Archived media from monitored chats will appear here.</p></div><div id="empty-filter" class="empty-state" hidden><svg width="40" height="40" viewBox="0 0 24 24" fill="none" stroke="rgba(0,0,0,0.25)" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/></svg><p class="empty-title">No matching records</p><p class="empty-desc">Try adjusting the search text, chat scope, or status filters.</p><button id="empty-reset" class="btn-default" type="button">Reset filters</button></div>
<nav id="pager" class="pager" hidden aria-label="Report pages"><button id="pg-first" class="pager-btn" type="button" aria-label="First page">&laquo;</button><button id="pg-prev" class="pager-btn" type="button" aria-label="Previous page">&lsaquo;</button><span id="pg-info" class="pager-info">Page 1 / 1</span><button id="pg-next" class="pager-btn" type="button" aria-label="Next page">&rsaquo;</button><button id="pg-last" class="pager-btn" type="button" aria-label="Last page">&raquo;</button><span id="pg-range" class="pager-range"></span></nav></main></div>

<button id="back-top" class="back-top" type="button" aria-label="Back to top"><svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m18 15-6-6-6 6"/></svg></button>

<template id="tpl-group"><section class="group"><div class="ghead"><div class="ghead-left"><span class="chat"></span><span class="topic-pill" hidden></span><span class="msgid"></span><button type="button" class="sender" hidden></button><span class="mtime" hidden></span><span class="g-tags"></span></div><div class="ghead-actions" hidden><a class="chat-link" target="_blank" rel="noopener noreferrer" href="#">Open in chat &#8599;</a></div></div><p class="cap" hidden></p><div class="gbody"></div></section></template>
<template id="tpl-file"><a class="file" target="_blank" rel="noopener noreferrer"><div class="thumb-wrap"><img class="thumb" loading="lazy" decoding="async" alt="" hidden><div class="thumb-placeholder"><div class="thumb-icon" aria-hidden="true"></div><span class="thumb-type"></span></div><span class="ver-pill" hidden></span></div><div class="fmeta"><div class="fname"></div><div class="ftags" hidden></div><div class="fsub"><span class="fnote"></span><span class="fsize"></span></div></div></a></template>
)AYUHTML"_q;
		html += uR"AYUHTML(<template id="tpl-note"><p class="note"><svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="12" cy="12" r="10"/><line x1="12" y1="8" x2="12" y2="12"/><line x1="12" y1="16" x2="12.01" y2="16"/></svg><span></span></p></template>
<template id="tpl-day"><div class="day-header"></div></template>

<dialog id="lightbox" closedby="any" aria-labelledby="lb-title"><div class="lb-head"><div class="lb-title-wrap"><h1 id="lb-title" class="lb-title">Preview</h1><span id="lb-ver" class="tag" hidden></span><span id="lb-status" class="tag" hidden></span></div><div class="lb-controls"><span id="lb-index" class="lb-index">1 / 1</span><button id="lb-prev" class="icon-btn" type="button" aria-label="Previous item"><svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m15 18-6-6 6-6"/></svg></button><button id="lb-next" class="icon-btn" type="button" aria-label="Next item"><svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m9 18 6-6-6-6"/></svg></button><button id="lb-close" class="icon-btn" type="button" aria-label="Close preview"><svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M18 6 6 18M6 6l12 12"/></svg></button></div></div><div id="lb-stage" class="lb-stage"></div><div class="lb-foot"><div class="lb-info"><div id="lb-meta" class="lb-meta"></div><p id="lb-cap" class="lb-cap" hidden></p><div class="lb-path-row"><code id="lb-path" class="lb-path"></code><button id="lb-copy" class="btn-link" type="button">Copy path</button></div></div><div class="lb-actions"><a id="lb-raw" class="btn-default-link" href="#" target="_blank" rel="noopener noreferrer">Open file &#8599;</a><a id="lb-chat" class="btn-primary" href="#" target="_blank" rel="noopener noreferrer" hidden>Open in chat &#8599;</a></div></div></dialog>

<script src="MONITOR-REPORT-data/manifest.js"></script>
<script>
(() => {
'use strict';

const manifest = window.MR_MANIFEST;
const PAGE_SIZE = 2500;
const TYPE_LABELS = {
  photo: 'Photo',
  video: 'Video',
  gif: 'GIF',
  video_note: 'Video note',
  audio: 'Audio',
  voice: 'Voice',
  document: 'Document',
};
const TYPE_ORDER = ['photo', 'video', 'gif', 'video_note', 'audio', 'voice', 'document'];
const AVATAR_SVG = '<svg width="12" height="12" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M20 21v-2a4 4 0 0 0-4-4H8a4 4 0 0 0-4 4v2"/><circle cx="12" cy="7" r="4"/></svg>';
const ICON_VIDEO = '<svg width="26" height="26" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><polygon points="6 3 20 12 6 21 6 3"/></svg>';
const ICON_GIF = '<svg width="26" height="26" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><rect x="2" y="4" width="20" height="16" rx="2"/><path d="M10 9l5 3-5 3V9z"/></svg>';
const ICON_AUDIO = '<svg width="26" height="26" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 2a3 3 0 0 0-3 3v7a3 3 0 0 0 6 0V5a3 3 0 0 0-3-3Z"/><path d="M19 10v2a7 7 0 0 1-14 0v-2"/><line x1="12" y1="19" x2="12" y2="22"/></svg>';
const ICON_DOC = '<svg width="26" height="26" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/><polyline points="14 2 14 8 20 8"/></svg>';

const $ = (id) => document.getElementById(id);
const feed = $('feed');
const feedGroups = $('feed-groups');
const loading = $('report-loading');
const loadingDesc = $('report-loading-desc');
const emptyReport = $('empty-report');
const emptyReportTitle = $('empty-report-title');
const emptyReportDesc = $('empty-report-desc');
const emptyBox = $('empty-filter');
const qInput = $('q');
const qClear = $('q-clear');
const typeSel = $('type-filter');
const sortSel = $('sort-mode');
const statusBtns = Array.from(document.querySelectorAll('[data-filter-status]'));
const visibleCount = $('visible-count');
const resetBtn = $('reset-filters');
const emptyResetBtn = $('empty-reset');
const backTop = $('back-top');
const tree = $('tree');
const treeFilter = $('tree-filter');
const siderToggle = $('sider-toggle');
const siderClose = $('sider-close');
const siderBackdrop = $('sider-backdrop');
const scopeChip = $('scope-chip');
const scopeLabel = $('scope-label');
const scopeClear = $('scope-clear');
const senderChip = $('sender-chip');
const senderLabel = $('sender-label');
const senderClear = $('sender-clear');
const tabChats = $('tab-chats');
const tabSenders = $('tab-senders');
const chatPane = $('chat-pane');
const senderPane = $('sender-pane');
const topbar = document.querySelector('.topbar');
const toolbarWrap = document.querySelector('.toolbar-wrap');
const pager = $('pager');
const pgFirst = $('pg-first');
const pgPrev = $('pg-prev');
const pgInfo = $('pg-info');
const pgNext = $('pg-next');
const pgLast = $('pg-last');
const pgRange = $('pg-range');
const groupTpl = $('tpl-group');
const fileTpl = $('tpl-file');
const noteTpl = $('tpl-note');
const dayTpl = $('tpl-day');
const dialog = $('lightbox');
const lbTitle = $('lb-title');
const lbVer = $('lb-ver');
const lbStatus = $('lb-status');
const lbIndex = $('lb-index');
const lbPrev = $('lb-prev');
const lbNext = $('lb-next');
const lbClose = $('lb-close');
const lbStage = $('lb-stage');
)AYUHTML"_q;
		html += uR"AYUHTML(const lbMeta = $('lb-meta');
const lbCap = $('lb-cap');
const lbPath = $('lb-path');
const lbCopy = $('lb-copy');
const lbRaw = $('lb-raw');
const lbChat = $('lb-chat');

let groups = [];
let filteredGroups = [];
let page = 1;
let pageCount = 1;
let activeStatus = 'all';
let activePeer = 'all';
let activeCtx = 'all';
let activeSender = 'all';
let activeSenderName = '';
let activeSenderLabel = '';
let activeTab = 'chats';
let chatFilterText = '';
let senderFilterText = '';
let searchTimer = 0;
let currentList = [];
let currentIdx = -1;

const senderAllCounts = new Map();
const senderAllDeleted = new Map();
const senderPeerCounts = new Map();
const senderPeerDeleted = new Map();
const senderCtxCounts = new Map();
const senderCtxDeleted = new Map();
let senderScopeSig = '';

function showLoadError(message) {
  loading.hidden = true;
  feedGroups.replaceChildren();
  emptyBox.hidden = true;
  pager.hidden = true;
  loadingDesc.textContent = '';
  emptyReport.hidden = false;
  emptyReportTitle.textContent = 'Report data unavailable';
  emptyReportDesc.textContent = message;
}

function typeLabel(type) {
  return TYPE_LABELS[type] || type;
}

function iconSvg(type) {
  if (type === 'video' || type === 'video_note') return ICON_VIDEO;
  if (type === 'gif') return ICON_GIF;
  if (type === 'voice' || type === 'audio') return ICON_AUDIO;
  return ICON_DOC;
}

function makeTag(text, cls) {
  const tag = document.createElement('span');
  tag.className = 'tag' + (cls ? ' ' + cls : '');
  tag.textContent = text;
  return tag;
}

function makeBadges(count, deleted) {
  const badges = document.createElement('span');
  badges.className = 'tree-badges';
  if (deleted > 0) {
    const del = document.createElement('span');
    del.className = 'tree-del';
    del.textContent = String(deleted);
    badges.appendChild(del);
  }
  const cnt = document.createElement('span');
  cnt.className = 'tree-cnt';
  cnt.textContent = String(count);
  badges.appendChild(cnt);
  return badges;
}

function makeExpandButton(expanded) {
  const button = document.createElement('button');
  button.type = 'button';
  button.className = 'tree-exp';
  button.setAttribute('aria-label', 'Toggle sub-items');
  button.setAttribute('aria-expanded', expanded ? 'true' : 'false');
  button.innerHTML = '<svg width="12" height="12" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"><path d="m9 18 6-6-6-6"/></svg>';
  return button;
}

function buildHeader() {
  const totalGroups = manifest && Number.isFinite(manifest.groups) ? manifest.groups : groups.length;
  const totalRows = manifest && Number.isFinite(manifest.rows) ? manifest.rows : 0;
  const counts = (manifest && manifest.counts) || {};
  $('report-updated').textContent = (manifest && manifest.updatedText) || '—';
  $('report-records').textContent = totalRows + ' records';
  $('report-messages').textContent = totalGroups + ' messages';
  $('report-bytes').textContent = (manifest && manifest.bytesText) || '—';
  $('cnt-all').textContent = String(totalGroups);
  $('cnt-deleted').textContent = String(counts.deleted || 0);
  $('cnt-replaced').textContent = String(counts.replaced || 0);
  $('cnt-duplicate').textContent = String(counts.duplicate || 0);
  $('cnt-failed').textContent = String(counts.failed || 0);
  $('tab-chats-count').textContent = String(totalGroups);
  $('tab-senders-count').textContent = String((manifest && manifest.senders || []).length);
}

function buildTypeFilter() {
  const types = (manifest && manifest.types || []).slice().sort((a, b) => {
    const ia = TYPE_ORDER.indexOf(a);
    const ib = TYPE_ORDER.indexOf(b);
    const na = ia < 0 ? TYPE_ORDER.length : ia;
    const nb = ib < 0 ? TYPE_ORDER.length : ib;
    return (na - nb) || a.localeCompare(b);
  });
  for (const type of types) {
    const option = document.createElement('option');
    option.value = type;
    option.textContent = typeLabel(type);
    typeSel.appendChild(option);
  }
}

function buildChatTree() {
  const chats = (manifest && manifest.chats) || [];
  chatPane.replaceChildren();
  const all = document.createElement('div');
  all.className = 'tree-item selected';
  all.setAttribute('role', 'treeitem');
  all.tabIndex = 0;
  all.dataset.peer = 'all';
  all.dataset.ctx = 'all';
  const spacer = document.createElement('span');
  spacer.className = 'tree-spacer';
  all.appendChild(spacer);
  const allLabel = document.createElement('span');
  allLabel.className = 'tree-label';
  allLabel.textContent = 'All chats';
  all.appendChild(allLabel);
  all.appendChild(makeBadges(manifest && Number.isFinite(manifest.groups) ? manifest.groups : groups.length, 0));
  chatPane.appendChild(all);

  let chatIdx = 0;
  for (const chat of chats) {
    const children = Array.isArray(chat.children) ? chat.children : [];
    const hasChildren = children.length > 0;
    const expanded = hasChildren && (children.length <= 8 || chatIdx === 0);
    ++chatIdx;

    const group = document.createElement('div');
    group.className = 'tree-group';
    const item = document.createElement('div');
    item.className = 'tree-item';
    item.setAttribute('role', 'treeitem');
    item.tabIndex = 0;
    item.dataset.peer = String(chat.id);
    item.dataset.ctx = 'all';
    item.dataset.chatName = chat.name || '';
    item.appendChild(hasChildren ? makeExpandButton(expanded) : (() => {
      const s = document.createElement('span');
      s.className = 'tree-spacer';
      return s;
    })());
    const label = document.createElement('span');
    label.className = 'tree-label';
    label.title = chat.name || '';
    label.textContent = chat.name || ('chat ' + chat.id);
    item.appendChild(label);
    item.appendChild(makeBadges(chat.count || 0, chat.deleted || 0));
    group.appendChild(item);

    if (hasChildren) {
      const list = document.createElement('div');
      list.className = 'tree-children';
      list.setAttribute('role', 'group');
)AYUHTML"_q;
		html += uR"AYUHTML(      if (!expanded) list.hidden = true;
      for (const sub of children) {
        const subItem = document.createElement('div');
        subItem.className = 'tree-item tree-sub-item';
        subItem.setAttribute('role', 'treeitem');
        subItem.tabIndex = 0;
        subItem.dataset.peer = String(chat.id);
        subItem.dataset.ctx = sub.key || 'all';
        subItem.dataset.chatName = chat.name || '';
        if (sub.kind === 'post') {
          const kind = document.createElement('span');
          kind.className = 'tree-kind post';
          kind.textContent = 'P';
          subItem.appendChild(kind);
        } else if (sub.kind === 'topic') {
          const kind = document.createElement('span');
          kind.className = 'tree-kind';
          kind.textContent = '#';
          subItem.appendChild(kind);
        }
        const subLabel = document.createElement('span');
        subLabel.className = 'tree-label';
        subLabel.title = sub.label || '';
        subLabel.textContent = sub.label || '';
        subItem.appendChild(subLabel);
        subItem.appendChild(makeBadges(sub.count || 0, sub.deleted || 0));
        list.appendChild(subItem);
      }
      group.appendChild(list);
    }
    chatPane.appendChild(group);
  }
}

function buildSenderTree() {
  const senders = (manifest && manifest.senders) || [];
  senderPane.replaceChildren();
  const all = document.createElement('div');
  all.className = 'tree-item tree-sender-item selected';
  all.setAttribute('role', 'treeitem');
  all.tabIndex = 0;
  all.dataset.senderId = 'all';
  const spacer = document.createElement('span');
  spacer.className = 'tree-spacer';
  all.appendChild(spacer);
  const allLabel = document.createElement('span');
  allLabel.className = 'tree-label';
  allLabel.textContent = 'All senders';
  all.appendChild(allLabel);
  all.appendChild(makeBadges(senders.length, 0));
  senderPane.appendChild(all);

  const nameCounts = new Map();
  for (const sender of senders) {
    const key = (sender.name || '').toLocaleLowerCase();
    nameCounts.set(key, (nameCounts.get(key) || 0) + 1);
  }
  for (const sender of senders) {
    const name = sender.name || ('#' + sender.id);
    const duplicated = (nameCounts.get((sender.name || '').toLocaleLowerCase()) || 0) > 1;
    const row = document.createElement('div');
    row.className = 'tree-item tree-sender-item';
    row.setAttribute('role', 'treeitem');
    row.tabIndex = 0;
    row.dataset.senderId = String(sender.id);
    row.dataset.senderName = sender.name || '';
    if (duplicated) row.dataset.senderDup = '1';
    const avatar = document.createElement('span');
    avatar.className = 'sender-avatar';
    avatar.setAttribute('aria-hidden', 'true');
    avatar.innerHTML = AVATAR_SVG;
    const label = document.createElement('span');
    label.className = 'tree-label';
    label.title = name + ' (#' + sender.id + ')';
    label.textContent = name;
    row.appendChild(avatar);
    row.appendChild(label);
    if (duplicated) {
      const id = document.createElement('span');
      id.className = 'tree-id';
      id.textContent = '#' + sender.id;
      row.appendChild(id);
    }
    row.appendChild(makeBadges(sender.count || 0, sender.deleted || 0));
    senderPane.appendChild(row);
  }
}

function buildSenderCounts() {
  for (const group of groups) {
    const sid = String(group.si || 0);
    if (sid === '0') continue;
    const peer = String(group.p);
    const skey = peer + '|' + group.ck;
    const deleted = group.del === 1;
    senderAllCounts.set(sid, (senderAllCounts.get(sid) || 0) + 1);
    let peerMap = senderPeerCounts.get(peer);
    if (!peerMap) senderPeerCounts.set(peer, peerMap = new Map());
    peerMap.set(sid, (peerMap.get(sid) || 0) + 1);
    let ctxMap = senderCtxCounts.get(skey);
    if (!ctxMap) senderCtxCounts.set(skey, ctxMap = new Map());
    ctxMap.set(sid, (ctxMap.get(sid) || 0) + 1);
    if (deleted) {
      senderAllDeleted.set(sid, (senderAllDeleted.get(sid) || 0) + 1);
      let peerDel = senderPeerDeleted.get(peer);
      if (!peerDel) senderPeerDeleted.set(peer, peerDel = new Map());
      peerDel.set(sid, (peerDel.get(sid) || 0) + 1);
      let ctxDel = senderCtxDeleted.get(skey);
      if (!ctxDel) senderCtxDeleted.set(skey, ctxDel = new Map());
      ctxDel.set(sid, (ctxDel.get(sid) || 0) + 1);
    }
  }
}

function applySenderVisibility(force) {
  const sig = activePeer + '|' + activeCtx;
  if (!force && sig === senderScopeSig) return;
  senderScopeSig = sig;
  const peerCounts = activePeer === 'all'
    ? senderAllCounts
    : (activeCtx === 'all'
      ? (senderPeerCounts.get(activePeer) || new Map())
      : (senderCtxCounts.get(activePeer + '|' + activeCtx) || new Map()));
  const peerDeleted = activePeer === 'all'
    ? senderAllDeleted
    : (activeCtx === 'all'
      ? (senderPeerDeleted.get(activePeer) || new Map())
      : (senderCtxDeleted.get(activePeer + '|' + activeCtx) || new Map()));
  const q = treeFilter.value.trim().toLowerCase();
  let inScope = 0;
  for (const row of senderPane.querySelectorAll('.tree-sender-item')) {
    if (row.dataset.senderId === 'all') continue;
    const sid = row.dataset.senderId;
    const count = peerCounts.get(sid) || 0;
    const selected = row.classList.contains('selected');
    const visible = count > 0 || selected;
    const hay = ((row.querySelector('.tree-label')?.textContent || '') + ' ' + sid).toLowerCase();
    row.hidden = !visible || (!!q && !hay.includes(q));
    const cnt = row.querySelector('.tree-cnt');
    if (cnt) cnt.textContent = String(count);
    const del = row.querySelector('.tree-del');
    if (del) {
      const dc = peerDeleted.get(sid) || 0;
      del.textContent = String(dc);
      del.hidden = dc === 0;
    }
    if (count > 0) ++inScope;
  }
  const allRow = senderPane.querySelector('.tree-sender-item[data-sender-id="all"]');
  if (allRow) {
    const cnt = allRow.querySelector('.tree-cnt');
    if (cnt) cnt.textContent = String(inScope);
  }
)AYUHTML"_q;
		html += uR"AYUHTML(  const tabCnt = tabSenders.querySelector('.tab-cnt');
  if (tabCnt) tabCnt.textContent = String(inScope);
  tabSenders.title = activePeer === 'all'
    ? (inScope + ' senders')
    : (inScope + ' senders in this scope');
}

function updateScopeChip() {
  const selected = tree.querySelector('.tree-item.selected:not(.tree-sender-item)');
  if (activePeer === 'all') {
    scopeChip.hidden = true;
  } else {
    const chatText = selected?.dataset.chatName || selected?.querySelector('.tree-label')?.textContent || '';
    const subText = activeCtx !== 'all'
      ? (selected?.querySelector('.tree-label')?.textContent || '')
      : '';
    scopeLabel.textContent = subText ? (chatText + ' › ' + subText) : chatText;
    scopeChip.hidden = false;
  }
  if (activeSender === 'all') {
    senderChip.hidden = true;
  } else {
    senderLabel.textContent = 'by ' + (activeSenderLabel || activeSenderName);
    senderChip.hidden = false;
  }
  tabChats.classList.toggle('has-filter', activePeer !== 'all' || activeCtx !== 'all');
  tabSenders.classList.toggle('has-filter', activeSender !== 'all');
  scopeLabel.title = scopeLabel.textContent;
  senderLabel.title = senderLabel.textContent;
}

function updatePager() {
  const total = filteredGroups.length;
  if (total === 0 || pageCount <= 1) {
    pager.hidden = true;
    return;
  }
  pager.hidden = false;
  const start = (page - 1) * PAGE_SIZE + 1;
  const end = Math.min(page * PAGE_SIZE, total);
  pgInfo.textContent = 'Page ' + page + ' / ' + pageCount;
  pgRange.textContent = 'Showing ' + start + '–' + end + ' of ' + total + ' messages';
  pgFirst.disabled = pgPrev.disabled = page <= 1;
  pgNext.disabled = pgLast.disabled = page >= pageCount;
}

function renderPage() {
  const start = (page - 1) * PAGE_SIZE;
  const pageGroups = filteredGroups.slice(start, start + PAGE_SIZE);
  feedGroups.replaceChildren();
  let currentDay = null;
  const fragment = document.createDocumentFragment();
  for (const group of pageGroups) {
    const day = group.d || 'Unknown date';
    if (day !== currentDay) {
      currentDay = day;
      const header = dayTpl.content.firstElementChild.cloneNode(true);
      header.dataset.day = day;
      header.textContent = day;
      fragment.appendChild(header);
    }
    fragment.appendChild(renderGroup(group));
  }
  feedGroups.appendChild(fragment);
}

function renderGroup(group) {
  const node = groupTpl.content.firstElementChild.cloneNode(true);
  node.dataset.peer = String(group.p);
  node.dataset.ctx = group.ck || '_direct';
  node.dataset.sender = String(group.si || 0);
  node.dataset.msg = String(group.m || 0);
  node.dataset.day = group.d || '';
  node.dataset.ts = String(group.t || 0);
  node.dataset.delTs = String(group.dts || 0);
  node.dataset.deleted = group.del ? '1' : '0';
  node.dataset.replaced = group.rep ? '1' : '0';
  node.dataset.duplicate = group.dup ? '1' : '0';
  node.dataset.failed = group.fail ? '1' : '0';
  node.dataset.types = group.ty || '';

  node.querySelector('.chat').textContent = group.c || ('chat ' + group.p);
  const pill = node.querySelector('.topic-pill');
  if (group.cl) {
    pill.hidden = false;
    pill.className = 'topic-pill' + (group.cc === 'post' ? ' post' : '');
    pill.title = group.cl;
    pill.textContent = group.cl;
  }
  node.querySelector('.msgid').textContent = '#' + group.m;
  const sender = node.querySelector('.sender');
  if (group.si && group.sn) {
    sender.hidden = false;
    sender.dataset.senderId = String(group.si);
    sender.title = 'Filter by this sender';
    sender.textContent = 'by ' + group.sn;
  }
  const time = node.querySelector('.mtime');
  if (group.tm) {
    time.hidden = false;
    time.textContent = group.tm;
  }
  const tags = node.querySelector('.g-tags');
  for (const tag of (group.tags || [])) tags.appendChild(makeTag(tag[0], tag[1]));
  const actions = node.querySelector('.ghead-actions');
  if (group.ln) {
    actions.hidden = false;
    actions.querySelector('a').href = group.ln;
  }
  const caption = node.querySelector('.cap');
  if (group.cap) {
    caption.hidden = false;
    caption.textContent = group.cap;
  }
  const body = node.querySelector('.gbody');
  let files = null;
  for (const item of (group.f || [])) {
    if (item.k === 'm') {
      files = null;
      const note = noteTpl.content.firstElementChild.cloneNode(true);
      note.querySelector('span').textContent = item.r || 'Deleted (media not archived)';
      body.appendChild(note);
      continue;
    }
    if (!files) {
      files = document.createElement('div');
      files.className = 'files';
      body.appendChild(files);
    }
    files.appendChild(renderFile(group, item));
  }
  return node;
}

function renderFile(group, file) {
  const node = fileTpl.content.firstElementChild.cloneNode(true);
  const href = file.u || '';
  if (href) {
    node.href = href;
  } else {
    node.href = '#';
    node.addEventListener('click', (event) => event.preventDefault());
  }
  node.dataset.lb = file.lb ? '1' : '0';
  node.dataset.type = file.ty || '';
  node.dataset.name = file.n || '';
  node.dataset.rel = file.r || '';
  node.dataset.chat = group.c || '';
  node.dataset.sender = group.sn || '';
  node.dataset.msg = '#' + group.m;
  node.dataset.time = group.tm || '';
  node.dataset.size = file.sz || '';
  node.dataset.ver = file.v || '';
  node.dataset.status = file.st || '';
  node.dataset.statusCls = file.sc || '';
  node.dataset.cap = group.cap || '';
  node.dataset.link = group.ln || '';

  const thumb = node.querySelector('.thumb');
  const placeholder = node.querySelector('.thumb-placeholder');
  const setPlaceholder = (label) => {
    placeholder.hidden = false;
    placeholder.querySelector('.thumb-icon').innerHTML = iconSvg(file.ty || '');
    placeholder.querySelector('.thumb-type').textContent = label;
  };
  if (file.ty === 'photo' && file.lb) {
    thumb.hidden = false;
    thumb.src = href;
    thumb.alt = '';
    placeholder.hidden = true;
)AYUHTML"_q;
		html += uR"AYUHTML(    thumb.addEventListener('error', () => {
      thumb.remove();
      setPlaceholder('missing');
    }, {once: true});
  } else {
    thumb.remove();
    setPlaceholder(typeLabel(file.ty || 'document'));
  }

  const version = node.querySelector('.ver-pill');
  if (file.v) {
    version.hidden = false;
    version.textContent = file.v;
  }
  const name = node.querySelector('.fname');
  name.textContent = file.n || '';
  name.title = file.n || '';
  const tags = node.querySelector('.ftags');
  for (const tag of (file.tags || [])) tags.appendChild(makeTag(tag[0], tag[1]));
  tags.hidden = !(file.tags && file.tags.length);
  const note = node.querySelector('.fnote');
  note.textContent = file.note || '';
  note.title = file.note || '';
  node.querySelector('.fsize').textContent = file.sz || '';
  return node;
}

function applyFilters() {
  const query = qInput.value.trim().toLowerCase();
  const type = typeSel.value;
  const sort = sortSel.value;
  qClear.hidden = query.length === 0;
  filteredGroups = [];
  for (const group of groups) {
    if (activeStatus !== 'all') {
      if (activeStatus === 'deleted' && group.del !== 1) continue;
      if (activeStatus === 'replaced' && !(group.rep > 0)) continue;
      if (activeStatus === 'duplicate' && group.dup !== 1) continue;
      if (activeStatus === 'failed' && group.fail !== 1) continue;
    }
    if (activePeer !== 'all' && String(group.p) !== activePeer) continue;
    if (activeCtx !== 'all' && group.ck !== activeCtx) continue;
    if (activeSender !== 'all' && String(group.si || 0) !== activeSender) continue;
    if (type !== 'all' && !(group.tya || []).includes(type)) continue;
    if (query && !(group.ql || '').includes(query)) continue;
    filteredGroups.push(group);
  }
  if (sort === 'oldest') {
    filteredGroups.sort((a, b) => (a.t - b.t) || (a.m - b.m));
  } else if (sort === 'invisible') {
    filteredGroups.sort((a, b) => {
      const pa = a.del ? 2 : (a.rep ? 1 : 0);
      const pb = b.del ? 2 : (b.rep ? 1 : 0);
      if (pa !== pb) return pb - pa;
      const da = Number(a.dts || 0);
      const db = Number(b.dts || 0);
      if (da !== db) return db - da;
      return (b.t - a.t) || (b.m - a.m);
    });
  } else {
    filteredGroups.sort((a, b) => (b.t - a.t) || (b.m - a.m));
  }
  pageCount = Math.max(1, Math.ceil(filteredGroups.length / PAGE_SIZE));
  if (page > pageCount) page = pageCount;
  renderPage();
  visibleCount.textContent = filteredGroups.length + ' / ' + groups.length + ' messages';
  resetBtn.hidden = !(activeStatus !== 'all'
    || activePeer !== 'all'
    || activeCtx !== 'all'
    || activeSender !== 'all'
    || type !== 'all'
    || query !== ''
    || sort !== 'newest');
  emptyReport.hidden = groups.length !== 0;
  emptyBox.hidden = !(groups.length > 0 && filteredGroups.length === 0);
  pager.hidden = filteredGroups.length === 0;
  updatePager();
  updateScopeChip();
  applySenderVisibility();
}

function goPage(next) {
  const target = Math.min(Math.max(1, next), pageCount);
  if (target === page) return;
  page = target;
  renderPage();
  updatePager();
  window.scrollTo({top: 0, behavior: 'smooth'});
}

function selectTreeItem(item) {
  for (const selected of tree.querySelectorAll('.tree-item.selected:not(.tree-sender-item)')) {
    selected.classList.remove('selected');
  }
  item.classList.add('selected');
  activePeer = item.dataset.peer || 'all';
  activeCtx = item.dataset.ctx || 'all';
  page = 1;
  setDrawer(false);
  applyFilters();
}

function selectSenderItem(item) {
  if (activeTab !== 'senders') setTab('senders');
  for (const selected of tree.querySelectorAll('.tree-sender-item.selected')) {
    selected.classList.remove('selected');
  }
  item.classList.add('selected');
  activeSender = item.dataset.senderId || 'all';
  activeSenderName = item.dataset.senderName || '';
  activeSenderLabel = activeSender === 'all'
    ? ''
    : (item.dataset.senderDup === '1'
      ? (activeSenderName + ' #' + activeSender)
      : activeSenderName);
  page = 1;
  setDrawer(false);
  applyFilters();
}

function applyTreeFilter() {
  const query = treeFilter.value.trim().toLowerCase();
  if (activeTab === 'senders') {
    applySenderVisibility(true);
    return;
  }
  for (const group of tree.querySelectorAll('.tree-group')) {
    const chatItem = group.querySelector(':scope > .tree-item');
    const chatText = (chatItem?.querySelector('.tree-label')?.textContent || '').toLowerCase();
    const children = Array.from(group.querySelectorAll('.tree-sub-item'));
    const list = group.querySelector('.tree-children');
    const exp = group.querySelector('.tree-exp');
    if (!query) {
      group.hidden = false;
      for (const child of children) child.hidden = false;
      if (list && exp) list.hidden = exp.getAttribute('aria-expanded') !== 'true';
      continue;
    }
    const chatMatches = chatText.includes(query);
    let anyChild = false;
    for (const child of children) {
      const subText = (child.querySelector('.tree-label')?.textContent || '').toLowerCase();
      const match = chatMatches || subText.includes(query);
      child.hidden = !match;
      if (match) anyChild = true;
    }
    group.hidden = !(chatMatches || anyChild);
    if (list && anyChild) {
      list.hidden = false;
      if (exp) exp.setAttribute('aria-expanded', 'true');
    }
  }
}

function setTab(tab) {
  if (activeTab === 'chats') chatFilterText = treeFilter.value;
  else senderFilterText = treeFilter.value;
  activeTab = tab;
  tabChats.setAttribute('aria-pressed', tab === 'chats' ? 'true' : 'false');
  tabSenders.setAttribute('aria-pressed', tab === 'senders' ? 'true' : 'false');
  chatPane.hidden = tab !== 'chats';
  senderPane.hidden = tab !== 'senders';
  treeFilter.value = tab === 'chats' ? chatFilterText : senderFilterText;
  treeFilter.placeholder = tab === 'chats'
    ? 'Filter chats, topics, posts...'
    : 'Filter senders by name or #id...';
  applyTreeFilter();
}

function setDrawer(open) {
)AYUHTML"_q;
		html += uR"AYUHTML(  const wasOpen = document.body.classList.contains('drawer-open');
  if (open) {
    document.body.classList.add('drawer-open');
    feed.inert = true;
    topbar.inert = true;
    toolbarWrap.inert = true;
    (activeTab === 'senders' ? tabSenders : tabChats).focus();
  } else {
    document.body.classList.remove('drawer-open');
    feed.inert = false;
    topbar.inert = false;
    toolbarWrap.inert = false;
    if (wasOpen && window.innerWidth <= 960) siderToggle.focus();
  }
}

function focusBrowserTab(tab) {
  if (window.innerWidth <= 960) {
    siderToggle.focus();
  } else if (document.body.classList.contains('sider-collapsed')) {
    qInput.focus();
  } else {
    (tab === 'senders' ? tabSenders : tabChats).focus();
  }
}

function resetAll() {
  chatFilterText = '';
  senderFilterText = '';
  treeFilter.value = '';
  setTab('chats');
  activeStatus = 'all';
  for (const button of statusBtns) {
    button.setAttribute('aria-pressed', button.dataset.filterStatus === 'all' ? 'true' : 'false');
  }
  qInput.value = '';
  typeSel.value = 'all';
  sortSel.value = 'newest';
  const rootItem = tree.querySelector('.tree-item[data-peer="all"]');
  if (rootItem) {
    for (const selected of tree.querySelectorAll('.tree-item.selected:not(.tree-sender-item)')) {
      selected.classList.remove('selected');
    }
    rootItem.classList.add('selected');
  }
  for (const selected of tree.querySelectorAll('.tree-sender-item.selected')) {
    selected.classList.remove('selected');
  }
  const allSender = tree.querySelector('.tree-sender-item[data-sender-id="all"]');
  if (allSender) allSender.classList.add('selected');
  activePeer = 'all';
  activeCtx = 'all';
  activeSender = 'all';
  activeSenderName = '';
  activeSenderLabel = '';
  page = 1;
  applyFilters();
  qInput.focus();
}

function visibleMediaCards() {
  return Array.from(feed.querySelectorAll('.file[data-lb="1"]')).filter((element) => {
    const group = element.closest('.group');
    return group && !group.hidden;
  });
}

function showStageFallback(message) {
  lbStage.innerHTML = '';
  const box = document.createElement('div');
  box.className = 'lb-fallback';
  box.textContent = message;
  lbStage.appendChild(box);
}

function renderLightbox(index) {
  if (index < 0 || index >= currentList.length) return;
  currentIdx = index;
  const element = currentList[index];
  const data = element.dataset;
  lbTitle.textContent = data.name || 'Preview';
  lbIndex.textContent = (index + 1) + ' / ' + currentList.length;
  lbPrev.disabled = index === 0;
  lbNext.disabled = index === currentList.length - 1;
  if (data.ver) {
    lbVer.textContent = data.ver;
    lbVer.hidden = false;
  } else {
    lbVer.hidden = true;
  }
  if (data.status) {
    lbStatus.textContent = data.status;
    lbStatus.className = 'tag ' + (data.statusCls || '');
    lbStatus.hidden = false;
  } else {
    lbStatus.hidden = true;
  }

  lbStage.innerHTML = '';
  const href = element.getAttribute('href') || '';
  if (data.type === 'photo') {
    const img = document.createElement('img');
    img.src = href;
    img.alt = data.name || '';
    img.addEventListener('error', () => showStageFallback('File not found on disk'), {once: true});
    lbStage.appendChild(img);
  } else if (data.type === 'video' || data.type === 'gif' || data.type === 'video_note') {
    const video = document.createElement('video');
    video.src = href;
    video.controls = true;
    video.autoplay = true;
    video.playsInline = true;
    if (data.type === 'gif') {
      video.loop = true;
      video.muted = true;
    }
    video.addEventListener('error', () => showStageFallback((data.type || 'Media').toUpperCase() + ' preview unavailable · use Open file'), {once: true});
    lbStage.appendChild(video);
  } else if (data.type === 'audio' || data.type === 'voice') {
    const audio = document.createElement('audio');
    audio.src = href;
    audio.controls = true;
    audio.addEventListener('error', () => showStageFallback('Audio preview unavailable · use Open file'), {once: true});
    lbStage.appendChild(audio);
  } else {
    showStageFallback((data.type || 'document').toUpperCase() + (data.size ? ' · ' + data.size : ''));
  }

  const sender = data.sender ? ('by ' + data.sender) : '';
  lbMeta.textContent = [data.chat, sender, data.msg, data.time, data.type, data.size].filter(Boolean).join(' · ');
  if (data.cap) {
    lbCap.textContent = data.cap;
    lbCap.hidden = false;
  } else {
    lbCap.hidden = true;
  }
  lbPath.textContent = data.rel || href;
  lbCopy.textContent = 'Copy path';
  lbRaw.href = href;
  if (data.link) {
    lbChat.href = data.link;
    lbChat.hidden = false;
  } else {
    lbChat.hidden = true;
  }
}

function bindEvents() {
  for (const button of statusBtns) {
    button.addEventListener('click', () => {
      activeStatus = button.dataset.filterStatus;
      for (const other of statusBtns) {
        other.setAttribute('aria-pressed', other === button ? 'true' : 'false');
      }
      page = 1;
      applyFilters();
    });
  }
  qInput.addEventListener('input', () => {
    window.clearTimeout(searchTimer);
    searchTimer = window.setTimeout(() => {
      page = 1;
      applyFilters();
    }, 80);
  });
  qClear.addEventListener('click', () => {
    window.clearTimeout(searchTimer);
    qInput.value = '';
    page = 1;
    applyFilters();
    qInput.focus();
  });
  typeSel.addEventListener('change', () => {
    page = 1;
    applyFilters();
  });
  sortSel.addEventListener('change', () => {
    page = 1;
    applyFilters();
  });
  tree.addEventListener('click', (event) => {
    const expand = event.target.closest('.tree-exp');
    if (expand) {
      event.stopPropagation();
      const group = expand.closest('.tree-group');
      const list = group?.querySelector('.tree-children');
      if (list) {
        const open = expand.getAttribute('aria-expanded') === 'true';
        expand.setAttribute('aria-expanded', open ? 'false' : 'true');
)AYUHTML"_q;
		html += uR"AYUHTML(        list.hidden = open;
      }
      return;
    }
    const senderItem = event.target.closest('.tree-sender-item');
    if (senderItem) {
      selectSenderItem(senderItem);
      return;
    }
    const item = event.target.closest('.tree-item');
    if (item) selectTreeItem(item);
  });
  tree.addEventListener('keydown', (event) => {
    if (event.key === 'Enter' || event.key === ' ') {
      const senderItem = event.target.closest('.tree-sender-item');
      if (senderItem && !event.target.closest('.tree-exp')) {
        event.preventDefault();
        selectSenderItem(senderItem);
        return;
      }
      const item = event.target.closest('.tree-item');
      if (item && !event.target.closest('.tree-exp')) {
        event.preventDefault();
        selectTreeItem(item);
      }
    }
  });
  treeFilter.addEventListener('input', () => {
    if (activeTab === 'chats') chatFilterText = treeFilter.value;
    else senderFilterText = treeFilter.value;
    applyTreeFilter();
  });
  tabChats.addEventListener('click', () => setTab('chats'));
  tabSenders.addEventListener('click', () => setTab('senders'));
  siderToggle.addEventListener('click', () => {
    if (window.innerWidth <= 960) {
      setDrawer(!document.body.classList.contains('drawer-open'));
    } else {
      document.body.classList.toggle('sider-collapsed');
    }
  });
  siderClose.addEventListener('click', () => setDrawer(false));
  siderBackdrop.addEventListener('click', () => setDrawer(false));

  scopeClear.addEventListener('click', () => {
    const rootItem = tree.querySelector('.tree-item[data-peer="all"]');
    if (rootItem) selectTreeItem(rootItem);
    focusBrowserTab('chats');
  });
  senderClear.addEventListener('click', () => {
    const allSender = tree.querySelector('.tree-sender-item[data-sender-id="all"]');
    if (allSender) selectSenderItem(allSender);
    else {
      activeSender = 'all';
      activeSenderName = '';
      activeSenderLabel = '';
      page = 1;
      applyFilters();
    }
    focusBrowserTab('senders');
  });
  resetBtn.addEventListener('click', resetAll);
  emptyResetBtn.addEventListener('click', resetAll);
  pgFirst.addEventListener('click', () => goPage(1));
  pgPrev.addEventListener('click', () => goPage(page - 1));
  pgNext.addEventListener('click', () => goPage(page + 1));
  pgLast.addEventListener('click', () => goPage(pageCount));

  feed.addEventListener('click', (event) => {
    const senderButton = event.target.closest('.sender[data-sender-id]');
    if (senderButton) {
      event.preventDefault();
      const item = tree.querySelector('.tree-sender-item[data-sender-id="' + senderButton.dataset.senderId + '"]');
      if (item) selectSenderItem(item);
      return;
    }
    const file = event.target.closest('.file[data-lb="1"]');
    if (!file) return;
    if (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey || event.button !== 0) return;
    event.preventDefault();
    currentList = visibleMediaCards();
    const index = currentList.indexOf(file);
    if (index < 0) return;
    renderLightbox(index);
    dialog.showModal();
  });

  lbPrev.addEventListener('click', () => renderLightbox(currentIdx - 1));
  lbNext.addEventListener('click', () => renderLightbox(currentIdx + 1));
  lbClose.addEventListener('click', () => dialog.close());
  dialog.addEventListener('close', () => {
    lbStage.innerHTML = '';
    dialog.returnValue = '';
  });
  if (!('closedBy' in HTMLDialogElement.prototype)) {
    const outside = (event) => {
      const rect = dialog.getBoundingClientRect();
      return event.clientX < rect.left || event.clientX > rect.right || event.clientY < rect.top || event.clientY > rect.bottom;
    };
    let pressedOutside = false;
    dialog.addEventListener('pointerdown', (event) => { pressedOutside = outside(event); });
    dialog.addEventListener('pointerup', (event) => { if (pressedOutside && outside(event)) dialog.close(); });
  }
  lbCopy.addEventListener('click', async () => {
    const text = lbPath.textContent || '';
    try {
      await navigator.clipboard.writeText(text);
    } catch {
      const area = document.createElement('textarea');
      area.value = text;
      area.style.position = 'fixed';
      area.style.opacity = '0';
      document.body.appendChild(area);
      area.select();
      document.execCommand('copy');
      area.remove();
    }
    lbCopy.textContent = 'Copied ✓';
    window.setTimeout(() => { lbCopy.textContent = 'Copy path'; }, 1400);
  });

  document.addEventListener('keydown', (event) => {
    if (dialog.open) {
      if (event.key === 'ArrowLeft') {
        event.preventDefault();
        renderLightbox(currentIdx - 1);
      } else if (event.key === 'ArrowRight') {
        event.preventDefault();
        renderLightbox(currentIdx + 1);
      }
      return;
    }
    if (event.key === 'Escape' && document.body.classList.contains('drawer-open')) {
      setDrawer(false);
      return;
    }
    if (event.key === '/' && document.activeElement !== qInput && !['INPUT', 'TEXTAREA', 'SELECT'].includes(document.activeElement?.tagName)) {
      event.preventDefault();
      qInput.focus();
    }
  });
  window.addEventListener('resize', () => {
    if (window.innerWidth > 960 && document.body.classList.contains('drawer-open')) {
      setDrawer(false);
    }
  });
  window.addEventListener('scroll', () => {
    backTop.classList.toggle('visible', window.scrollY > 360);
  }, {passive: true});
  backTop.addEventListener('click', () => {
    window.scrollTo({top: 0, behavior: 'smooth'});
  });
}

function start(chunks) {
  groups = [];
  for (const chunk of chunks) {
    if (!Array.isArray(chunk)) continue;
    for (const group of chunk) groups.push(group);
  }
  for (const group of groups) {
    group.tya = (group.ty || '').split(' ').filter(Boolean);
    group.ql = (group.q || '').toLowerCase();
  }
  buildHeader();
  buildTypeFilter();
  buildChatTree();
  buildSenderTree();
  buildSenderCounts();
)AYUHTML"_q;
		html += uR"AYUHTML(  bindEvents();
  loading.hidden = true;
  applyFilters();
}

function startLoad() {
  if (!manifest || !Array.isArray(manifest.chunks)) {
    showLoadError('Report data is missing. Open AyuGram to regenerate it.');
    return;
  }
  const names = manifest.chunks;
  if (!names.length) {
    start([]);
    return;
  }
  const chunks = new Array(names.length);
  let loaded = 0;
  let failed = false;
  loadingDesc.textContent = '0 / ' + names.length;
  window.MR_CHUNK = (index, data) => {
    if (Number.isInteger(index) && index >= 0 && index < chunks.length) {
      chunks[index] = data;
    }
  };
  names.forEach((name, index) => {
    const script = document.createElement('script');
    script.src = 'MONITOR-REPORT-data/' + name;
    script.async = true;
    script.onload = () => {
      if (failed) return;
      if (!Array.isArray(chunks[index])) {
        failed = true;
        showLoadError('Report data chunk incomplete: ' + name);
        return;
      }
      ++loaded;
      loadingDesc.textContent = loaded + ' / ' + names.length;
      if (loaded === names.length) start(chunks);
    };
    script.onerror = () => {
      if (failed) return;
      failed = true;
      showLoadError('Report data chunk missing: ' + name);
    };
    document.head.appendChild(script);
  });
}

startLoad();
})();

</script>

</body></html>
)AYUHTML"_q;
		return html;
	}();
	return result;
}

} // namespace

const QString &ReportShellHtml() {
	return ShellHtml();
}

} // namespace AyuFeatures::Monitor
