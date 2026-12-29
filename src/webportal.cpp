/**
 * @file webportal.cpp
 * @brief WiFiManager captive portal configuration — custom graphite UI (Tag78.meteo).
 *
 * Внешний вид портала полностью задаётся локальными CSS и JS через штатные
 * хуки WiFiManager (setCustomHeadElement / setCustomMenuHTML / setTitle /
 * setMenu / setShowBack). Шаблоны и код библиотеки не изменяются.
 *
 * MIT License — Meteo Station Project
 */

#include "webportal.h"
#include "cfg_validate.h"
#include "common.h"
#include "nvscfg.h"
#include <atomic>

// флаг для сохранения данных
std::atomic<bool> shouldSaveConfig{false};
static const char *TAG = "WM";

constexpr int PORTAL_TIMEOUT_SEC = 120;

// Flag: portal page title (document title)
static const char PORTAL_TITLE[] = "Tag78.meteo";


// Flag: <style> block of the portal
static const char PORTAL_HEAD[] PROGMEM = R"rawliteral(
<style>
  :root{
    --bg:#15191e; --card:#222830; --card-border:#44494d; --field:#181d23;
    --border:#48515a; --line:#353d46; --muted:#a9b5c1; --accent:#ffb847;
    --text:#f5f6f7; --on-accent:#16191d;
  }
  *,*::before,*::after{box-sizing:border-box;}
  html,body{
    margin:0; padding:0; min-height:100%;
    background:var(--bg)!important; color:var(--text)!important;
    font-family:'Segoe UI',system-ui,-apple-system,'Helvetica Neue',Arial,sans-serif;
    font-size:16px; line-height:1.35; text-align:left!important;
  }
  body{padding:24px 20px 28px;}
  .wrap{
    display:block!important; width:100%!important; max-width:430px!important;
    min-width:0!important; margin:0 auto!important; padding:0!important;
    text-align:left!important;
  }
  .wrap > br{display:none!important;}
  hr{display:none!important;}

  /* ── Header ─────────────────────────────────────────── */
  .wm-top{
    display:flex!important; align-items:center; gap:12px; margin:0 0 2px!important;
    padding:0!important; font-size:18px; font-weight:650; color:var(--text);
  }
  .wm-top svg{
    width:23px; height:23px; flex:none; fill:none; stroke:currentColor;
    stroke-width:1.8; stroke-linecap:round; stroke-linejoin:round;
  }
  .wm-top .wm-ic-logo{display:flex;color:var(--accent);}
  .wm-top .wm-brand{color:#fff;font-weight:650;font-size:18px;letter-spacing:.1px;}
  .wm-top .wm-info{
    margin-left:auto; display:inline-flex; align-items:center; justify-content:center;
    color:var(--accent)!important; text-decoration:none; padding:2px; border-radius:8px;
  }
  .wm-top .wm-info:hover{color:#ffd27d!important;}
  .wm-top .wm-info:focus-visible{outline:2px solid var(--accent);outline-offset:3px;}

  /* ── Headings / intro ───────────────────────────────── */
  h1{
    display:block!important; font-size:30px!important; font-weight:650!important;
    letter-spacing:-.8px; line-height:1.12; color:var(--text);
    margin:27px 0 4px!important; padding:0!important; border:0!important;
    text-align:left!important;
  }
  h3{
    font-size:16px!important; font-weight:600; color:var(--text);
    margin:24px 0 10px!important; padding:0 0 8px!important;
    border:0!important; border-bottom:1px solid var(--line)!important;
    letter-spacing:0; text-transform:none; text-align:left;
  }
  .wm-sub{display:block;color:var(--muted);font-size:14px;line-height:1.4;margin:0;}
  .wm-meta{display:block;color:var(--muted);font-size:13px;line-height:1.4;margin-top:6px;word-break:break-word;}

  /* ── Labels & inputs ────────────────────────────────── */
  label{
    display:block; color:var(--muted)!important; font-size:14px!important;
    font-weight:400!important; text-transform:none!important; letter-spacing:0!important;
    margin:10px 0 6px!important; padding:0!important;
  }
  input:not([type=checkbox]):not([type=radio]):not([type=file]):not([type=submit]):not([type=button]),
  select{
    display:block; width:100%; height:46px; margin:0!important; padding:0 13px!important;
    background:var(--field)!important; border:1px solid var(--border)!important;
    border-radius:8px; color:var(--text)!important; font-family:inherit;
    font-size:16px!important; line-height:1.2; outline:none; box-shadow:none;
    appearance:none; -webkit-appearance:none;
  }
  input:not([type=checkbox]):not([type=radio]):not([type=file]):not([type=submit]):not([type=button]):focus,
  select:focus{
    border-color:var(--accent)!important; box-shadow:0 0 0 3px rgba(255,184,71,.18)!important;
  }
  input::placeholder{color:var(--muted);opacity:.7;}
  input:disabled{opacity:.55;}
  input[type=file]{
    display:block; width:100%; margin:8px 0!important; padding:10px!important;
    background:var(--field); border:1px solid var(--border); border-radius:8px;
    color:var(--text); font-size:14px; font-family:inherit;
  }
  a{color:var(--accent)!important;text-decoration:none;font-weight:600;}
  a:hover{color:#ffd27d!important;}

  /* ── Base buttons (stock pages) ─────────────────────── */
  form button:not(.wm-sec-head), input[type=submit], input[type=button]{
    display:flex; align-items:center; justify-content:center; gap:10px;
    width:100%; min-height:48px; margin:10px 0 0!important; padding:11px 16px!important;
    background:var(--field)!important; color:var(--text)!important;
    border:1px solid var(--border)!important; border-radius:10px;
    font-family:inherit; font-size:15px; font-weight:600; line-height:1.25!important;
    text-align:center; cursor:pointer; box-shadow:none;
  }
  form button:not(.wm-sec-head):hover{border-color:var(--accent)!important;color:var(--accent)!important;}
  form button.D:not(.wm-sec-head), button.D{
    background:rgba(248,113,113,.10)!important; border-color:#7f3a3a!important;
    color:#fca5a5!important;
  }

  /* ── Sections / accordion ───────────────────────────── */
  .wm-sections{margin:22px 0 0;padding:0;}
  .wm-sec{
    padding:0!important; margin:0!important; border-bottom:1px solid var(--line);
    background:transparent;
  }
  .wm-sec.wm-card{
    background:var(--card)!important; border:1px solid var(--card-border)!important;
    border-radius:10px!important; margin-bottom:12px!important; overflow:hidden;
  }
  .wm-sec-head{
    display:flex!important; align-items:center; gap:12px; width:100%;
    min-height:74px; margin:0!important; padding:10px 15px!important;
    background:transparent!important; border:0!important; border-radius:0!important;
    box-shadow:none!important; color:var(--text)!important; font-family:inherit;
    font-size:17px; font-weight:600; line-height:1.25!important; text-align:left!important;
    cursor:pointer;
  }
  .wm-sec-head:hover{background:rgba(255,255,255,.02)!important;}
  .wm-sec-head:focus-visible{outline:2px solid var(--accent);outline-offset:-2px;}
  .wm-num{
    flex:none; width:22px; color:var(--accent);
    font-family:Consolas,ui-monospace,SFMono-Regular,Menlo,monospace;
    font-style:normal; font-size:14px; font-weight:400;
  }
  .wm-row-main{display:flex;flex-direction:column;align-items:flex-start;min-width:0;flex:1;gap:2px;}
  .wm-row-main b{font-size:17px;font-weight:600;color:var(--text);line-height:1.25;}
  .wm-row-main small{
    display:block; max-width:100%; overflow:hidden; text-overflow:ellipsis;
    white-space:nowrap; color:var(--muted); font-size:14px; font-weight:400; line-height:1.3;
  }
  .wm-sec.wm-open > .wm-sec-head .wm-row-main b{color:var(--accent);}
  .wm-chev{
    display:flex; align-items:center; justify-content:center; flex:none;
    margin-left:auto; color:var(--muted);
  }
  .wm-chev svg{
    width:22px; height:22px; fill:none; stroke:currentColor; stroke-width:1.8;
    stroke-linecap:round; stroke-linejoin:round;
  }
  .wm-body{padding:0 16px 18px!important;margin:0!important;}
  html.wm-js .wm-sec:not(.wm-open) > .wm-body{display:none;}

  /* ── Fields / icons inside lines ────────────────────── */
  .wm-field{margin:0!important;padding:0!important;}
  .wm-line{position:relative;display:flex;align-items:center;margin:0!important;padding:0!important;}
  .wm-line input{padding-right:44px!important;}
  .wm-ico{
    position:absolute; right:13px; top:50%; transform:translateY(-50%);
    display:flex; align-items:center; justify-content:center;
    color:var(--muted); pointer-events:none;
  }
  .wm-ico svg{
    width:20px; height:20px; fill:none; stroke:currentColor; stroke-width:1.8;
    stroke-linecap:round; stroke-linejoin:round;
  }
  .wm-eye{
    position:absolute; right:7px; top:50%; transform:translateY(-50%);
    display:flex; align-items:center; margin:0; padding:0;
  }
  .wm-eye input[type=checkbox]{position:absolute;opacity:0;width:1px;height:1px;margin:0;padding:0;}
  .wm-eye label{
    display:flex!important; align-items:center; justify-content:center;
    width:36px; height:36px; margin:0!important; padding:0!important;
    color:var(--muted)!important; cursor:pointer; border-radius:8px;
  }
  .wm-eye input[type=checkbox]:checked + label{color:var(--accent)!important;}
  .wm-eye input[type=checkbox]:focus-visible + label{outline:2px solid var(--accent);outline-offset:1px;}
  .wm-eye label svg{
    width:21px; height:21px; fill:none; stroke:currentColor; stroke-width:1.8;
    stroke-linecap:round; stroke-linejoin:round;
  }

  /* ── Wi-Fi scan list ────────────────────────────────── */
  .wm-caption{display:block;color:var(--muted);font-size:13px;line-height:1.4;margin:2px 0 6px;}
  .wm-scan-panel{margin:8px 0 0!important;padding:0!important;}
  html.wm-js .wm-scan-panel:not(.wm-open){display:none;}
  .wm-line .wm-dd-btn{
    position:absolute; right:4px; top:50%; transform:translateY(-50%);
    display:flex!important; align-items:center!important; justify-content:center!important;
    width:38px!important; height:38px!important; min-height:0!important;
    margin:0!important; padding:0!important; background:transparent!important;
    border:0!important; border-radius:8px!important; color:var(--muted)!important;
    box-shadow:none!important; line-height:1!important; cursor:pointer;
  }
  .wm-line .wm-dd-btn:hover{color:var(--accent)!important;}
  .wm-line .wm-dd-btn:focus-visible{outline:2px solid var(--accent);outline-offset:1px;}
  .wm-line .wm-dd-btn svg{
    width:20px; height:20px; fill:none; stroke:currentColor; stroke-width:1.8;
    stroke-linecap:round; stroke-linejoin:round;
  }
  .wm-scanlist{
    display:flex!important; flex-direction:column; gap:8px; margin:0 0 4px!important;
    padding:0 2px 0 0!important; max-height:222px; overflow-y:auto;
  }
  .wm-scanlist > div{
    position:relative!important; display:flex!important; align-items:center;
    flex:0 0 auto!important; flex-shrink:0!important;
    height:46px; min-height:46px; margin:0!important; padding:0 58px 0 13px!important;
    background:var(--field); border:1px solid var(--border); border-radius:8px;
    cursor:pointer;
  }
  .wm-scanlist > div:hover{border-color:var(--accent);}
  .wm-scanlist > div > a{
    flex:1; min-width:0; overflow:hidden; text-overflow:ellipsis; white-space:nowrap;
    color:var(--text)!important; font-size:16px; font-weight:500; line-height:1.3;
    text-decoration:none;
  }
  .wm-scanlist > div > a:hover{color:var(--accent)!important;}
  .wm-scanlist > div .q{
    position:absolute; right:12px; top:50%; transform:translateY(-50%);
    float:none; display:inline-flex; align-items:center; justify-content:center;
    height:auto; min-width:0; margin:0; padding:0;
  }
  .wm-scanlist > div .q[role=img]{display:none;}
  .wm-scanlist > div .q:not([role=img]){
    padding:3px 8px; border-radius:20px; background:rgba(255,184,71,.14);
    color:var(--accent); font-size:11px; font-weight:700; text-align:center;
  }
  .wm-scanlist > div .q:after,
  .wm-scanlist > div .q:before{content:none!important;display:none!important;}
  .wm-empty{
    display:flex; align-items:center; min-height:46px; margin:0!important; padding:0 13px!important;
    background:var(--field); border:1px dashed var(--border); border-radius:8px;
    color:var(--muted); font-size:14px; line-height:1.35;
  }

  /* ── Main CTA ───────────────────────────────────────── */
  .wrap > form{margin:14px 0 0!important;padding:0!important;}
  .wrap > form.wm-form{margin:0!important;}
  .wm-form button.wm-cta{
    display:flex!important; align-items:center; justify-content:center; gap:10px;
    width:100%; height:54px; min-height:54px; margin:24px 0 0!important;
    padding:0 18px!important; background:var(--accent)!important; border:0!important;
    border-radius:10px!important; color:var(--on-accent)!important;
    font-family:inherit; font-size:17px; font-weight:600; line-height:1.2!important;
    letter-spacing:0; cursor:pointer; box-shadow:0 4px 14px rgba(255,184,71,.16)!important;
  }
  .wm-form button.wm-cta:hover{background:#ffc666!important;color:var(--on-accent)!important;}
  .wm-form button.wm-cta:active{opacity:.82;}
  .wm-form button.wm-cta svg{
    width:20px; height:20px; fill:none; stroke:currentColor; stroke-width:2;
    stroke-linecap:round; stroke-linejoin:round;
  }
  .wrap > form.wm-refresh button,
  .wrap > form.wm-back button{
    min-height:44px; background:transparent!important; border-color:var(--line)!important;
    color:var(--muted)!important; font-size:14px;
  }
  .wrap > form.wm-refresh button:hover,
  .wrap > form.wm-back button:hover{color:var(--accent)!important;border-color:var(--accent)!important;}
  .wrap > form.wm-refresh button svg,
  .wrap > form.wm-back button svg{
    width:18px; height:18px; fill:none; stroke:currentColor; stroke-width:1.8;
    stroke-linecap:round; stroke-linejoin:round;
  }

  /* ── Root portal menu ───────────────────────────────── */
  .wm-menu{margin:22px 0 0;padding:0;}
  .wm-menu form{margin:0!important;padding:0!important;}
  .wm-menu form button{
    display:flex!important; align-items:center; justify-content:flex-start!important; gap:12px; width:100%!important;
    min-height:68px; margin:0!important; padding:10px 15px!important;
    background:transparent!important; border:0!important;
    border-bottom:1px solid var(--line)!important; border-radius:0!important;
    color:var(--text)!important; font-family:inherit; font-size:17px; font-weight:600;
    line-height:1.25!important; text-align:left!important; cursor:pointer; box-shadow:none!important;
  }
  .wm-menu form button:hover{color:var(--accent)!important;background:rgba(255,255,255,.02)!important;}
  .wm-menu form button.D{color:#fca5a5!important;background:transparent!important;border-color:transparent!important;border-bottom:1px solid var(--line)!important;}
  .wm-menu .wm-menu-sep{height:12px;margin:0;padding:0;border-bottom:1px solid var(--line);}
  .wm-backlink{
    display:flex; align-items:center; justify-content:center; min-height:44px;
    margin-top:10px; border:1px solid var(--line); border-radius:10px;
    color:var(--muted)!important; font-size:14px; font-weight:600; text-decoration:none;
  }
  .wm-backlink:hover{color:var(--accent)!important;border-color:var(--accent);}

  /* ── Messages ───────────────────────────────────────── */
  .msg{
    background:var(--card)!important; border:1px solid var(--card-border)!important;
    border-left:4px solid var(--accent)!important; border-radius:10px!important;
    color:var(--text)!important; font-size:15px!important; line-height:1.5;
    padding:18px!important; margin:18px 0!important; text-align:left!important;
  }
  .msg.S{border-left-color:#4ade80!important;}
  .msg.D{border-left-color:#f87171!important;}
  .msg strong{color:var(--text);}
  .msg em,.msg small{color:var(--muted);}

  /* ── Info page ──────────────────────────────────────── */
  dl{margin:0!important;padding:0!important;}
  dt{
    font-size:13px!important; color:var(--muted)!important; font-weight:500!important;
    padding:10px 0 2px!important; margin:0; line-height:1.35;
  }
  dd{
    margin:0!important; padding:0 0 10px!important; min-height:0!important;
    font-size:15px; color:var(--text); line-height:1.4; word-break:break-word;
    border-bottom:1px solid var(--line);
  }
  progress{width:100%;height:8px;accent-color:var(--accent);}
  table{width:100%;border-collapse:collapse;font-size:13px;margin:10px 0 0;}
  th,td{
    padding:8px 6px!important; text-align:left; vertical-align:top;
    border-bottom:1px solid var(--line); color:var(--text);
  }
  th{color:var(--muted)!important;font-weight:600;}
  td a{color:var(--accent)!important;word-break:break-all;}
  p{color:var(--muted);font-size:14px;line-height:1.5;}
</style>
)rawliteral" R"rawliteral(
<script>
(function(){
  "use strict";
  var P_WIFI='M2 8Q12 -1 22 8M5 12Q12 5 19 12M8 16Q12 12 16 16M12 20h.1';
  var P_PIN='M12 22S4 14 4 9a8 8 0 1 1 16 0c0 5-8 13-8 13ZM15 9a3 3 0 1 1-6 0 3 3 0 1 1 6 0';
  var P_BARS='M4 20v-4m5 4v-9m5 9V7m5 13V3';
  var P_REFRESH='M20 10a8 8 0 0 0-14-4L3 9m0-5v5h5m-4 5a8 8 0 0 0 14 4l3-3m0 5v-5h-5';
  var P_RIGHT='M9 6l6 6-6 6';
  var P_DOWN='M6 9l6 6 6-6';
  var P_UP='M6 15l6-6 6 6';
  var P_EYE='M2 12Q12 -2 22 12Q12 26 2 12ZM15 12a3 3 0 1 1-6 0 3 3 0 1 1 6 0';
  var P_CLOUD='M8 19h10a4 4 0 1 0-1-8A6 6 0 0 0 5 12a3.6 3.6 0 0 0 3 7ZM17 3v2m4 2h2M11 3l1 1';
  var P_INFO='M22 12a10 10 0 1 1-20 0 10 10 0 1 1 20 0ZM12 11v5m0-9v.2';
  var P_ARROW='M5 12h14m-6-6 6 6-6 6';

  function svg(d,cls){
    return '<svg'+(cls?' class="'+cls+'"':'')+' viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="'+d+'"/></svg>';
  }
  var HEADER='<span class="wm-ic-logo">'+svg(P_CLOUD)+'</span><span class="wm-brand">Tag78.meteo</span><a class="wm-info" href="/info" aria-label="Информация о станции" title="Информация">'+svg(P_INFO)+'</a>';

  function el(tag,cls,html){
    var e=document.createElement(tag);
    if(cls) e.className=cls;
    if(html!=null) e.innerHTML=html;
    return e;
  }
  function txt(e){return e?String(e.textContent||'').replace(/^\s+|\s+$/g,''):'';}
  function byId(id){return document.getElementById(id);}
  function val(id){var e=byId(id);return e?String(e.value||'').replace(/^\s+|\s+$/g,''):'';}

  var TEXT_RU=[
    ['Saving Credentials','Сохранение настроек'],
    ['Trying to connect ESP to network.','Подключение станции к сети.'],
    ['If it fails reconnect to AP to try again','Если подключение не удалось, переподключитесь к точке доступа и повторите попытку.'],
    ['No AP set','Сеть не выбрана'],
    ['Authentication failure','Ошибка аутентификации'],
    ['AP not found','Сеть не найдена'],
    ['Could not connect','Не удалось подключиться'],
    ['Upload new firmware','Загрузка новой прошивки'],
    ['May not function inside captive portal, open in browser','Может не работать внутри captive portal — откройте в браузере'],
    ['Update failed!','Ошибка обновления!'],
    ['Reboot device and try again','Перезагрузите устройство и повторите попытку'],
    ['Update successful.','Обновление завершено.'],
    ['Device rebooting now...','Устройство перезагружается…'],
    ['Module will reset in a few seconds.','Устройство перезагрузится через несколько секунд.'],
    ['You can close the page, portal will continue to run','Страницу можно закрыть — портал продолжит работу.'],
    ['An error occured','Произошла ошибка'],
    ['Available pages','Доступные страницы'],
    ['Menu page.','Главная страница портала.'],
    ['Show WiFi scan results and enter WiFi configuration.(/wifi noscan)','Сканирование сетей и настройка Wi-Fi (/0wifi — без сканирования).'],
    ['Save WiFi configuration information and configure device. Needs variables supplied.','Сохранение настроек Wi-Fi и подключение станции.'],
    ['Parameter page','Страница параметров.'],
    ['Information page','Информация о станции.'],
    ['OTA Update','Обновление прошивки по сети.'],
    ['Close the captiveportal popup, config portal will remain active','Закрыть окно портала (портал продолжит работу).'],
    ['Exit Config portal, config portal will close','Выйти из портала настройки.'],
    ['Reboot the device','Перезагрузка устройства.'],
    ['Erase WiFi configuration and reboot device. Device will not reconnect to a network until new WiFi configuration data is entered.','Сброс настроек Wi-Fi и перезагрузка.'],
    ['Saved','Сохранено'],
    ['Erase WiFi config','Сбросить настройки Wi-Fi']
  ];

  function isDynamicText(node){
    var p=node?node.parentNode:null;
    while(p && p!==document.body){
      if(p.nodeType===1){
        var tag=p.tagName;
        if(tag==='INPUT'||tag==='SELECT'||tag==='TEXTAREA'||tag==='OPTION'||tag==='DD'||tag==='DT') return true;
        if(p.hasAttribute && p.hasAttribute('data-ssid')) return true;
        if(p.classList){
          if(p.classList.contains('wm-scanlist')||p.classList.contains('wm-scan-panel')||p.classList.contains('wm-meta')||p.classList.contains('wm-dd-btn')||p.classList.contains('wm-row-main')) return true;
          if(p.classList.contains('msg')&&p.querySelector&&p.querySelector('strong,em,small')) return true;
        }
      }
      p=p.parentNode;
    }
    return false;
  }

  function applyTextRules(root,pairs){
    if(!root||!document.createTreeWalker) return;
    var walker=document.createTreeWalker(root,NodeFilter.SHOW_TEXT,null,false);
    var n;
    while((n=walker.nextNode())){
      var t=n.nodeValue;
      if(!t) continue;
      var o=t;
      for(var i=0;i<pairs.length;i++){
        if(o.indexOf(pairs[i][0])>=0) o=o.split(pairs[i][0]).join(pairs[i][1]);
      }
      if(o!==t) n.nodeValue=o;
    }
  }

  function localize(root){
    if(!root||!document.createTreeWalker) return;
    var walker=document.createTreeWalker(root,NodeFilter.SHOW_TEXT,null,false);
    var n;
    while((n=walker.nextNode())){
      if(isDynamicText(n)) continue;
      var t=n.nodeValue;
      if(!t||!/[A-Za-z]/.test(t)) continue;
      var o=t;
      for(var i=0;i<TEXT_RU.length;i++){
        if(o.indexOf(TEXT_RU[i][0])>=0) o=o.split(TEXT_RU[i][0]).join(TEXT_RU[i][1]);
      }
      if(o!==t) n.nodeValue=o;
    }
  }

  function ensureHeader(wrap){
    var h=wrap.querySelector('.wm-top');
    if(!h){h=el('header','wm-top',HEADER);}
    else {h.className='wm-top'; h.innerHTML=HEADER;}
    if(wrap.firstChild!==h) wrap.insertBefore(h,wrap.firstChild);
    return h;
  }

  function pageIntro(wrap,title,sub,meta){
    document.title=title+' — Tag78.meteo';
    var top=wrap.querySelector('.wm-top');
    var h=wrap.querySelector('h1');
    if(!h) h=el('h1');
    h.textContent=title;
    if(top) wrap.insertBefore(h,top.nextSibling);
    else wrap.insertBefore(h,wrap.firstChild);
    var s=el('small','wm-sub');
    s.textContent=sub;
    wrap.insertBefore(s,h.nextSibling);
    if(meta){
      var m=el('small','wm-meta');
      m.textContent=meta;
      wrap.insertBefore(m,s.nextSibling);
    }
    return {h:h,sub:s,meta:meta?wrap.querySelector('.wm-meta'):null};
  }

  function utcLabel(sec){
    var n=Number(sec);
    if(!isFinite(n)) return '';
    var sign=n<0?'-':'+';
    var a=Math.abs(n);
    var h=Math.floor(a/3600);
    var m=Math.floor((a%3600)/60);
    return 'UTC'+sign+h+(m?(':'+(m<10?'0':'')+m):'');
  }

  function createSection(num,title,open){
    var sec=el('section','wm-sec'+(open?' wm-open wm-card':''));
    var head=el('button','wm-sec-head');
    head.type='button';
    head.setAttribute('aria-expanded',open?'true':'false');
    head.innerHTML='<i class="wm-num">'+num+'</i><span class="wm-row-main"><b>'+title+'</b><small></small></span><span class="wm-chev">'+svg(open?P_UP:P_RIGHT)+'</span>';
    var body=el('div','wm-body');
    sec.appendChild(head);
    sec.appendChild(body);
    head.addEventListener('click',function(){ toggleSection(sec); });
    return {sec:sec,head:head,body:body,sub:head.querySelector('small')};
  }

  function toggleSection(sec){
    var open=!sec.classList.contains('wm-open');
    if(open){sec.classList.add('wm-open');sec.classList.add('wm-card');}
    else{sec.classList.remove('wm-open');sec.classList.remove('wm-card');}
    var head=sec.querySelector('.wm-sec-head');
    if(head){
      head.setAttribute('aria-expanded',open?'true':'false');
      var ch=head.querySelector('.wm-chev');
      if(ch) ch.innerHTML=svg(open?P_UP:P_RIGHT);
    }
  }

  function takeField(form,body,id,labelText){
    var inp=form.querySelector('#'+id);
    var lab=form.querySelector('label[for="'+id+'"]');
    if(!inp){
      if(lab){lab.textContent=labelText;body.appendChild(lab);}
      return null;
    }
    if(!lab){
      lab=el('label');
      lab.setAttribute('for',id);
    }
    lab.textContent=labelText;
    var f=el('div','wm-field');
    f.appendChild(lab);
    f.appendChild(inp);
    body.appendChild(f);
    return inp;
  }

  function refreshSummaries(s2,s3,s4){
    var lat=val('latitude'), lon=val('longitude'), gmt=val('gmt_offset_sec');
    var parts=[];
    if(lat||lon) parts.push((lat||'—')+', '+(lon||'—'));
    else parts.push('Координаты не заданы');
    if(gmt!==''){
      var u=utcLabel(gmt);
      parts.push(u||('GMT '+gmt));
    }
    if(s2&&s2.sub){s2.sub.textContent=parts.join(' · ');s2.sub.title=s2.sub.textContent;}
    var srv=val('server'), port=val('port');
    if(s3&&s3.sub){
      s3.sub.textContent=srv?(srv+(port?':'+port:'')):'Не настроен';
      s3.sub.title=s3.sub.textContent;
    }
    var ota=val('ota_url');
    if(s4&&s4.sub){
      s4.sub.textContent=ota?ota:'Автообновление отключено';
      s4.sub.title=s4.sub.textContent;
    }
  }

  function bindSummaries(s2,s3,s4){
    refreshSummaries(s2,s3,s4);
    var ids=['latitude','longitude','gmt_offset_sec','server','port','ota_url'];
    function upd(){refreshSummaries(s2,s3,s4);}
    for(var i=0;i<ids.length;i++){
      var e=byId(ids[i]);
      if(e){
        e.addEventListener('input',upd);
        e.addEventListener('change',upd);
      }
    }
  }

  function addParamSections(form,container){
    var s2=createSection('02','Координаты и время',false);
    takeField(form,s2.body,'latitude','Широта, ° (Open-Meteo)');
    takeField(form,s2.body,'longitude','Долгота, ° (Open-Meteo)');
    takeField(form,s2.body,'gmt_offset_sec','Смещение GMT, секунды');
    var s3=createSection('03','MQTT',false);
    takeField(form,s3.body,'server','Сервер MQTT');
    takeField(form,s3.body,'port','Порт MQTT');
    takeField(form,s3.body,'user','Логин MQTT');
    takeField(form,s3.body,'pass','Пароль MQTT');
    takeField(form,s3.body,'prefix','Префикс топиков MQTT');
    var s4=createSection('04','Обновления',false);
    takeField(form,s4.body,'ota_url','URL манифеста OTA (пусто — отключено)');
    container.appendChild(s2.sec);
    container.appendChild(s3.sec);
    container.appendChild(s4.sec);
    return {s2:s2,s3:s3,s4:s4};
  }

  function cleanDecor(form){
    var junk=form.querySelectorAll('br,hr');
    for(var i=0;i<junk.length;i++){
      if(junk[i].parentNode) junk[i].parentNode.removeChild(junk[i]);
    }
  }

  function wifiPage(wrap,form){
    var scanNodes=[];
    var scanText='';
    var child=wrap.firstChild, next;
    while(child){
      next=child.nextSibling;
      if(child.nodeType===1 && child.tagName==='DIV' && !child.classList.contains('wm-top') && child.querySelector('a[data-ssid]')){
        scanNodes.push(child);
      }
      else if(child.nodeType===3 && child.nodeValue && child.nodeValue.indexOf('No networks')>=0){
        scanText=child.nodeValue;
        wrap.removeChild(child);
      }
      child=next;
    }
    for(var i=0;i<scanNodes.length;i++){
      if(scanNodes[i].parentNode) scanNodes[i].parentNode.removeChild(scanNodes[i]);
    }

    pageIntro(wrap,'Настройка станции','Выберите сеть с интернетом для станции');
    var sub=wrap.querySelector('.wm-sub');
    wrap.insertBefore(form,sub.nextSibling);
    form.className=(form.className?form.className+' ':'')+'wm-form';

    var inputS=form.querySelector('#s');
    var inputP=form.querySelector('#p');
    var checkShow=form.querySelector('#showpass');
    var labelShow=form.querySelector('label[for="showpass"]');
    var labelS=form.querySelector('label[for="s"]');
    var labelP=form.querySelector('label[for="p"]');

    var wrapSections=el('div','wm-sections');
    var s1=createSection('01','Домашняя сеть Wi-Fi',true);

    /* SSID + collapsible scan list */
    if(inputS){
      if(!labelS){labelS=el('label');labelS.setAttribute('for','s');}
      labelS.textContent='Сеть Wi-Fi';
      var lineS=el('div','wm-line');
      lineS.appendChild(inputS);

      var panel=el('div','wm-scan-panel');
      panel.id='wm-scan-panel';
      var cap=el('span','wm-caption');
      if(scanNodes.length) cap.textContent='Найденные сети: '+scanNodes.length+' · нажмите для выбора';
      else cap.textContent='Сканирование сетей';
      panel.appendChild(cap);
      var list=el('div','wm-scanlist');
      if(scanNodes.length){
        for(var k=0;k<scanNodes.length;k++){
          list.appendChild(scanNodes[k]);
          var scanLink=scanNodes[k].querySelector('a[data-ssid]');
          if(scanLink) scanLink.addEventListener('click',function(){ setScanOpen(false); });
        }
      } else {
        list.appendChild(el('div','wm-empty','Сети не найдены. Нажмите «Обновить список».'));
      }
      panel.appendChild(list);

      var ddBtn=el('button','wm-dd-btn');
      ddBtn.type='button';
      ddBtn.setAttribute('aria-expanded','false');
      ddBtn.setAttribute('aria-controls','wm-scan-panel');
      ddBtn.setAttribute('aria-label','Показать список сетей');
      ddBtn.setAttribute('title','Показать список сетей');
      ddBtn.innerHTML=svg(P_DOWN);
      lineS.appendChild(ddBtn);

      var setScanOpen=function(open){
        if(open) panel.classList.add('wm-open');
        else panel.classList.remove('wm-open');
        ddBtn.setAttribute('aria-expanded',open?'true':'false');
        ddBtn.innerHTML=svg(open?P_UP:P_DOWN);
        var lab=open?'Скрыть список сетей':'Показать список сетей';
        ddBtn.setAttribute('aria-label',lab);
        ddBtn.setAttribute('title',lab);
      };
      ddBtn.addEventListener('click',function(){
        setScanOpen(!panel.classList.contains('wm-open'));
      });

      var fS=el('div','wm-field');
      fS.appendChild(labelS);
      fS.appendChild(lineS);
      s1.body.appendChild(fS);
      s1.body.appendChild(panel);
    }
    /* Password */
    if(inputP){
      if(!labelP){labelP=el('label');labelP.setAttribute('for','p');}
      labelP.textContent='Пароль сети';
      var lineP=el('div','wm-line');
      lineP.appendChild(inputP);
      if(checkShow&&labelShow){
        var eye=el('span','wm-eye');
        labelShow.innerHTML=svg(P_EYE);
        labelShow.setAttribute('aria-label','Показать пароль');
        labelShow.setAttribute('title','Показать пароль');
        eye.appendChild(checkShow);
        eye.appendChild(labelShow);
        lineP.appendChild(eye);
        checkShow.addEventListener('change',function(){
          setTimeout(function(){
            var shown=inputP.type!=='password';
            labelShow.setAttribute('aria-label',shown?'Скрыть пароль':'Показать пароль');
            labelShow.setAttribute('title',shown?'Скрыть пароль':'Показать пароль');
          },0);
        });
      }
      var fP=el('div','wm-field');
      fP.appendChild(labelP);
      fP.appendChild(lineP);
      s1.body.appendChild(fP);
    }
    wrapSections.appendChild(s1.sec);

    var extra=addParamSections(form,wrapSections);

    /* preserve unexpected native fields (e.g. static IP) */
    var left=form.querySelectorAll('label,input:not([type=submit]):not([type=button])');
    for(var n=0;n<left.length;n++){
      var node=left[n];
      if(node.closest && node.closest('.wm-field')) continue;
      if(node.id==='s'||node.id==='p'||node.id==='showpass') continue;
      if(node.closest && node.closest('.wm-sections')) continue;
      var tmp=el('div','wm-field');
      if(node.tagName==='LABEL' && node.getAttribute('for')){
        var inp2=form.querySelector('#'+node.getAttribute('for'));
        if(inp2 && !(inp2.closest && inp2.closest('.wm-field'))){
          tmp.appendChild(node);
          tmp.appendChild(inp2);
        } else {
          tmp.appendChild(node);
        }
      } else {
        tmp.appendChild(node);
      }
      s1.body.appendChild(tmp);
    }

    cleanDecor(form);

    var submit=form.querySelector('button[type="submit"],input[type="submit"]');
    if(submit){
      submit.className=(submit.className?submit.className+' ':'')+'wm-cta';
      if(submit.tagName==='BUTTON') submit.innerHTML='<span>Сохранить и подключить</span>'+svg(P_ARROW);
      else submit.value='Сохранить и подключить';
    }
    form.appendChild(wrapSections);
    if(submit) form.appendChild(submit);
    bindSummaries(extra.s2,extra.s3,extra.s4);

    /* native refresh / back forms */
    var forms=wrap.querySelectorAll('form');
    for(var j=0;j<forms.length;j++){
      var f=forms[j];
      if(f===form) continue;
      var b=f.querySelector('button');
      if(!b) continue;
      var t=txt(b);
      if(t==='Refresh'){
        f.className=(f.className?f.className+' ':'')+'wm-refresh';
        b.innerHTML=svg(P_REFRESH)+'<span>Обновить список</span>';
      } else if(t==='Back'){
        f.className=(f.className?f.className+' ':'')+'wm-back';
        b.innerHTML='<span>Назад</span>';
      }
    }
    if(!wrap.querySelector('form.wm-back')){
      var back=el('a','wm-backlink','Назад к меню портала');
      back.setAttribute('href','/');
      wrap.appendChild(back);
    }
    localize(wrap);
  }

  function paramsPage(wrap,form){
    pageIntro(wrap,'Параметры станции','Координаты, MQTT и обновления');
    var sub=wrap.querySelector('.wm-sub');
    wrap.insertBefore(form,sub.nextSibling);
    form.className=(form.className?form.className+' ':'')+'wm-form';
    var sections=el('div','wm-sections');
    var extra=addParamSections(form,sections);
    cleanDecor(form);
    var submit=form.querySelector('button[type="submit"],input[type="submit"]');
    if(submit){
      submit.className=(submit.className?submit.className+' ':'')+'wm-cta';
      if(submit.tagName==='BUTTON') submit.innerHTML='<span>Сохранить настройки</span>'+svg(P_ARROW);
      else submit.value='Сохранить настройки';
    }
    form.appendChild(sections);
    if(submit) form.appendChild(submit);
    bindSummaries(extra.s2,extra.s3,extra.s4);
    localize(wrap);
  }

  function rootPage(wrap){
    var oldH3=wrap.querySelector('h3');
    var meta='';
    if(oldH3){
      var ht=txt(oldH3);
      if(ht) meta='Портал: '+ht;
      if(oldH3.parentNode) oldH3.parentNode.removeChild(oldH3);
    }
    var intro=pageIntro(wrap,'Настройка станции','Выберите сеть с интернетом для станции',meta);
    var menu=el('div','wm-menu');
    wrap.appendChild(menu);

    var MENU_RU={
      'Configure WiFi':['Домашняя сеть Wi-Fi','Сеть, координаты, MQTT и обновления'],
      'Configure WiFi (No scan)':['Домашняя сеть Wi-Fi (без сканирования)','Ручной ввод SSID'],
      'Info':['Информация','Сведения о станции и сети'],
      'Setup':['Параметры','Координаты, MQTT и обновления'],
      'Close':['Закрыть окно портала','Портал продолжит работу'],
      'Restart':['Перезагрузка','Перезагрузить устройство'],
      'Exit':['Выход из портала','Завершить настройку'],
      'Erase':['Сброс настроек Wi-Fi','Удалить сохранённые сети'],
      'Update':['Обновление прошивки','Загрузка новой прошивки']
    };
    var forms=wrap.querySelectorAll('form');
    for(var i=0;i<forms.length;i++){
      var f=forms[i];
      var b=f.querySelector('button');
      if(!b) continue;
      var raw=txt(b);
      var ru=MENU_RU[raw]||[raw,''];
      b.innerHTML='<span class="wm-row-main"><b>'+ru[0]+'</b>'+(ru[1]?'<small>'+ru[1]+'</small>':'')+'</span><span class="wm-chev">'+svg(P_RIGHT)+'</span>';
      if(raw==='Erase') b.className=(b.className?b.className+' ':'')+'D';
      if(raw==='Update'){
        var sep=el('div','wm-menu-sep');
        menu.appendChild(sep);
      }
      menu.appendChild(f);
    }
    localize(wrap);
  }

  function infoPage(wrap){
    pageIntro(wrap,'Информация','Сведения о станции, памяти и сети');
    var DT_RU={
      'Chip rev':'Ревизия чипа',
      'Last reset reason':'Причина последней перезагрузки',
      'Access point hostname':'Имя точки доступа',
      'PSRAM Size':'Размер PSRAM',
      'Temperature':'Температура',
      'Flash chip ID':'ID флеш-памяти',
      'Core version':'Версия ядра',
      'Boot version':'Версия загрузчика',
      'Real flash size':'Реальный размер флеш-памяти',
      'Memory - Sketch size':'Память — размер прошивки',
      'Memory - Free heap':'Свободная память (heap)',
      'Uptime':'Время работы',
      'Chip ID':'ID чипа',
      'Flash size':'Размер флеш-памяти',
      'SDK version':'Версия SDK',
      'CPU frequency':'Частота CPU',
      'Access point IP':'IP точки доступа',
      'Access point MAC':'MAC точки доступа',
      'Access point SSID':'SSID точки доступа',
      'BSSID':'BSSID',
      'Station SSID':'SSID сети',
      'Station IP':'IP станции',
      'Station gateway':'Шлюз станции',
      'Station subnet':'Маска подсети станции',
      'DNS Server':'DNS-сервер',
      'Hostname':'Имя хоста',
      'Station MAC':'MAC станции',
      'Connected':'Подключено',
      'Autoconnect':'Автоподключение',
      'Arduino':'Arduino',
      'ESP-SDK/IDF':'ESP-SDK/IDF',
      'Build date':'Дата сборки'
    };
    var ddRules={
      'Uptime':[[' mins ',' мин '],[' secs',' сек']],
      'Memory - Free heap':[[' bytes available',' байт доступно']],
      'Memory - Sketch size':[['Used / Total bytes','Использовано / всего, байт']],
      'Flash size':[[' bytes',' байт']],
      'Real flash size':[[' bytes',' байт']],
      'PSRAM Size':[[' bytes',' байт']],
      'CPU frequency':[['MHz',' МГц']],
      'Last reset reason':[['Power on','Включение питания'],['Software reset','Программный сброс'],['Deep sleep','Глубокий сон'],['Brownout','Просадка питания']]
    };
    var ddMap={'Yes':'Да','No':'Нет','Enabled':'Включено','Disabled':'Отключено','Unknown':'Неизвестно'};
    var dts=wrap.querySelectorAll('dt');
    for(var i=0;i<dts.length;i++){
      var raw=txt(dts[i]);
      var dd=dts[i].nextElementSibling;
      if(dd && dd.tagName!=='DD') dd=null;
      if(dd && ddRules[raw]) applyTextRules(dd,ddRules[raw]);
      if(dd && ddMap[txt(dd)] && (raw==='Connected'||raw==='Autoconnect')){
        dd.textContent=ddMap[txt(dd)];
      }
      if(DT_RU[raw]) dts[i].textContent=DT_RU[raw];
    }
    var hs=wrap.querySelectorAll('h3');
    for(var k=0;k<hs.length;k++){
      var t=txt(hs[k]);
      if(t==='WiFi') hs[k].textContent='Wi-Fi';
      else if(t==='esp32') hs[k].textContent='ESP32';
      else if(t==='esp8266') hs[k].textContent='ESP8266';
      else if(t==='About') hs[k].textContent='О системе';
    }
    var forms=wrap.querySelectorAll('form');
    for(var m=0;m<forms.length;m++){
      var b=forms[m].querySelector('button');
      if(!b) continue;
      var bt=txt(b);
      if(bt==='Update'){b.innerHTML=svg(P_REFRESH)+'<span>Обновить прошивку</span>';}
      else if(bt==='Erase WiFi config'){b.innerHTML='<span>Сбросить настройки Wi-Fi</span>';}
      else if(bt==='Back'){b.innerHTML='<span>Назад</span>';}
    }
    if(!wrap.querySelector('form.wm-back')){
      var back2=el('a','wm-backlink','Назад к меню портала');
      back2.setAttribute('href','/');
      wrap.appendChild(back2);
    }
    localize(wrap);
  }

  function otherPage(wrap){
    var path=location.pathname;
    var pages={
      '/update':['Обновление прошивки','Загрузка новой прошивки из файла'],
      '/erase':['Сброс настроек Wi-Fi','Удаление сохранённых сетей и перезагрузка'],
      '/exit':['Выход из портала','Портал настройки будет остановлен'],
      '/restart':['Перезагрузка','Устройство перезагрузится через несколько секунд'],
      '/close':['Закрытие портала','Портал продолжит работу'],
      '/wifisave':['Сохранение настроек','Подключение станции к сети'],
      '/paramsave':['Сохранение настроек','Параметры станции сохранены']
    };
    var info=pages[path]||['Настройка станции','Портал настройки Tag78.meteo'];
    pageIntro(wrap,info[0],info[1]);
    var forms=wrap.querySelectorAll('form');
    for(var i=0;i<forms.length;i++){
      var b=forms[i].querySelector('button');
      if(!b) continue;
      var t=txt(b);
      if(t==='Update'){b.innerHTML=svg(P_REFRESH)+'<span>Обновить прошивку</span>';}
      else if(t==='Erase WiFi config'){b.innerHTML='<span>Сбросить настройки Wi-Fi</span>';}
      else if(t==='Back'){b.innerHTML='<span>Назад</span>';}
    }
    localize(wrap);
  }

  function init(){
    if(document.documentElement) document.documentElement.className+=' wm-js';
    var wrap=document.querySelector('.wrap');
    if(!wrap) return;
    ensureHeader(wrap);
    var wf=document.querySelector('form[action*="wifisave"]');
    if(wf){ wifiPage(wrap,wf); return; }
    var pf=document.querySelector('form[action*="paramsave"]');
    if(pf){ paramsPage(wrap,pf); return; }
    if(wrap.querySelector('dl')){ infoPage(wrap); return; }
    var forms=wrap.querySelectorAll('form');
    var isRoot=false;
    for(var i=0;i<forms.length;i++){
      var act=forms[i].getAttribute('action')||'';
      if(act==='/wifi'||act==='/0wifi'||act==='/info'||act==='/exit'||act==='/update') isRoot=true;
    }
    if(isRoot) rootPage(wrap);
    else otherPage(wrap);
  }

  if(document.readyState==='loading') document.addEventListener('DOMContentLoaded',init);
  else init();
})();
</script>
<script>
/* Portal keepalive: visible page pings the lightweight /status handler every 30 s
   so WiFiManager's web-client check extends the 120 s portal timeout. Hidden or
   left pages stop; visibility/page restore pings immediately, one timer only. */
(function(){
  var pages={'/':1,'/wifi':1,'/0wifi':1,'/param':1,'/info':1};
  if(!pages[location.pathname]) return;
  var INTERVAL_MS=30000;
  var timer=null, active=false, inFlight=false, ctrl=null;

  function clearTimer(){
    if(timer!==null){clearTimeout(timer);timer=null;}
  }
  function ping(){
    if(inFlight) return;
    inFlight=true;
    var opts={cache:'no-store',credentials:'same-origin'};
    var myCtrl=null;
    if(typeof AbortController==='function'){
      try{myCtrl=new AbortController();ctrl=myCtrl;opts.signal=myCtrl.signal;}catch(e){myCtrl=null;}
    }
    var done=function(){
      if(ctrl===myCtrl){ctrl=null;inFlight=false;}
    };
    try{
      var p=fetch('/status?_='+Date.now(),opts);
      if(p&&p.then) p.then(done,done); else done();
    }catch(e){done();}
  }
  function schedule(){
    clearTimer();
    if(!active) return;
    timer=setTimeout(tick,INTERVAL_MS);
  }
  function tick(){
    timer=null;
    if(!active||document.visibilityState!=='visible') return;
    ping();
    schedule();
  }
  function stop(){
    active=false;
    clearTimer();
    if(ctrl){try{ctrl.abort();}catch(e){}}
    ctrl=null;
    inFlight=false;
  }
  function start(withPing){
    if(document.visibilityState!=='visible'||active) return;
    active=true;
    if(withPing) ping();
    schedule();
  }
  document.addEventListener('visibilitychange',function(){
    if(document.visibilityState==='visible') start(true); else stop();
  });
  window.addEventListener('pagehide',stop);
  window.addEventListener('beforeunload',stop);
  window.addEventListener('pageshow',function(){
    if(document.visibilityState==='visible') start(true);
  });
  start(false);
})();
</script>
)rawliteral";

// Flag: branding header HTML injected into the portal menu (root page)
static const char PORTAL_BODY_HEADER[] PROGMEM = R"rawliteral(
<header class="wm-top">
  <span class="wm-ic-logo"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M8 19h10a4 4 0 1 0-1-8A6 6 0 0 0 5 12a3.6 3.6 0 0 0 3 7ZM17 3v2m4 2h2M11 3l1 1"/></svg></span>
  <span class="wm-brand">Tag78.meteo</span>
  <a class="wm-info" href="/info" aria-label="Информация о станции" title="Информация"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M22 12a10 10 0 1 1-20 0 10 10 0 1 1 20 0ZM12 11v5m0-9v.2"/></svg></a>
</header>
)rawliteral";

// callback уведомляющий о необходимости сохранить конфигурацию
void saveConfigCallback()
{
  ESP_LOGI(TAG, "Should save config");
  shouldSaveConfig = true;
}

// Общий обработчик сохранения параметров для первичного и MQTT-портала
static std::function<void()> make_save_params_callback(WiFiManager &wm)
{
  return [&wm]() {
    saveConfigCallback();
    if (wm.server != nullptr)
    {
      if (wm.server->uri() == F("/wifisave"))
      {
        // Пустые s и p: только сохранить параметры, не менять Wi-Fi
        if (wm.server->arg(F("s")).isEmpty() && wm.server->arg(F("p")).isEmpty())
          wm.setBreakAfterConfig(true);
      }
      else if (wm.server->uri() == F("/paramsave"))
      {
        wm.stopConfigPortal();
      }
    }
  };
}

// Constructor: initialize WiFiManagerParameter members and register with WiFiManager
WebConfig::WebConfig(WiFiManager &wm_ref)
    : wm(wm_ref),
      custom_mqtt_server("server", "Сервер MQTT"),
      custom_mqtt_port("port", "Порт MQTT"),
      custom_mqtt_user("user", "Логин MQTT"),
      custom_mqtt_pass("pass", "Пароль MQTT"),
      custom_mqtt_prefix("prefix", "Префикс топиков MQTT"),
      //custom_bot_token("bot_token", "Telegram bot token"),
      //custom_bot_chat_id("bot_chat_id", "Telegram bot chat ID"),
      custom_lat("latitude", "Широта, ° (Open-Meteo)"),
      custom_long("longitude", "Долгота, ° (Open-Meteo)"),
      custom_gmt_offset("gmt_offset_sec", "Смещение GMT, секунды"),
      custom_ota_url("ota_url", "URL манифеста OTA (пусто — отключено)", "", 96)
{
  wm.addParameter(&custom_mqtt_server);
  wm.addParameter(&custom_mqtt_port);
  wm.addParameter(&custom_mqtt_user);
  wm.addParameter(&custom_mqtt_pass);
  wm.addParameter(&custom_mqtt_prefix);
  //wm.addParameter(&custom_bot_token);
  //wm.addParameter(&custom_bot_chat_id);
  wm.addParameter(&custom_lat);
  wm.addParameter(&custom_long);
  wm.addParameter(&custom_gmt_offset);
  wm.addParameter(&custom_ota_url);
}

// Apply graphite styling to the WiFiManager instance
void WebConfig::apply_custom_ui()
{
  wm.setCustomHeadElement(PORTAL_HEAD);
  wm.setCustomMenuHTML(PORTAL_BODY_HEADER);
  wm.setTitle(PORTAL_TITLE);
  const char *menu[] = {"custom", "wifi", "info", "exit", "sep", "update"};
  wm.setMenu(menu, sizeof(menu) / sizeof(menu[0]));
}

// Обновить значения параметров WiFiManager из конфигурации
void WebConfig::load_params_from_config(const PrjCfgData &cfg)
{
  custom_mqtt_server.setValue(cfg.mqtt_server, sizeof(cfg.mqtt_server));
  custom_mqtt_port.setValue(cfg.mqtt_port, sizeof(cfg.mqtt_port));
  custom_mqtt_user.setValue(cfg.mqtt_user, sizeof(cfg.mqtt_user));
  custom_mqtt_pass.setValue(cfg.mqtt_pass, sizeof(cfg.mqtt_pass));
  custom_mqtt_prefix.setValue(cfg.mqtt_prefix, sizeof(cfg.mqtt_prefix));
  //custom_bot_token.setValue(cfg.bot_token, sizeof(cfg.bot_token));
  //custom_bot_chat_id.setValue(cfg.bot_chat_id, sizeof(cfg.bot_chat_id));
  custom_lat.setValue(cfg.latitude, sizeof(cfg.latitude));
  custom_long.setValue(cfg.longitude, sizeof(cfg.longitude));
  custom_gmt_offset.setValue(cfg.gmt_offset_sec, sizeof(cfg.gmt_offset_sec));
  custom_ota_url.setValue(cfg.ota_manifest_url, sizeof(cfg.ota_manifest_url));
}

// Прочитать обновлённые параметры из WiFiManager в конфигурацию
// snprintf гарантирует null-терминацию даже при усечении значения
void WebConfig::read_params_into_config(PrjCfgData &cfg)
{
  snprintf(cfg.mqtt_server, sizeof(cfg.mqtt_server), "%s", custom_mqtt_server.getValue());
  snprintf(cfg.mqtt_port, sizeof(cfg.mqtt_port), "%s", custom_mqtt_port.getValue());
  snprintf(cfg.mqtt_user, sizeof(cfg.mqtt_user), "%s", custom_mqtt_user.getValue());
  snprintf(cfg.mqtt_pass, sizeof(cfg.mqtt_pass), "%s", custom_mqtt_pass.getValue());
  snprintf(cfg.mqtt_prefix, sizeof(cfg.mqtt_prefix), "%s", custom_mqtt_prefix.getValue());
  //snprintf(cfg.bot_token, sizeof(cfg.bot_token), "%s", custom_bot_token.getValue());
  //snprintf(cfg.bot_chat_id, sizeof(cfg.bot_chat_id), "%s", custom_bot_chat_id.getValue());
  snprintf(cfg.latitude, sizeof(cfg.latitude), "%s", custom_lat.getValue());
  snprintf(cfg.longitude, sizeof(cfg.longitude), "%s", custom_long.getValue());
  snprintf(cfg.gmt_offset_sec, sizeof(cfg.gmt_offset_sec), "%s", custom_gmt_offset.getValue());
  snprintf(cfg.ota_manifest_url, sizeof(cfg.ota_manifest_url), "%s", custom_ota_url.getValue());
}

// Process autoconnect or config portal
void WebConfig::process_autoconnect_or_config(bool f_on_demand)
{
  PrjCfgData cfg;

  // Если WiFi уже подключен и не требуется принудительный портал — выходим сразу
  if (!f_on_demand && WiFi.status() == WL_CONNECTED)
    return;

  // Миграция конфигурации из LittleFS в NVS (при первом запуске после обновления)
  NvsCfg::migrate(/*delete_old_file=*/true);

  // читаем конфигурацию перед запуском портала конфигурирования
  const bool configOk = get_config(cfg);
  if (configOk)
  {
    ESP_LOGI(TAG, "WiFi SSID: %s", WiFi.SSID().c_str());
    ESP_LOGI(TAG, "Config loaded:");
    ESP_LOGI(TAG, "  mqtt_server    : %s", cfg.mqtt_server);
    ESP_LOGI(TAG, "  mqtt_port      : %s", cfg.mqtt_port);
    ESP_LOGI(TAG, "  mqtt_user      : %s", cfg.mqtt_user);
    ESP_LOGI(TAG, "  mqtt_pass      : ***");
    ESP_LOGI(TAG, "  mqtt_prefix    : %s", cfg.mqtt_prefix);
    //ESP_LOGI(TAG, "  bot_token      : %s", cfg.bot_token);
    //ESP_LOGI(TAG, "  bot_chat_id    : %s", cfg.bot_chat_id);
    ESP_LOGI(TAG, "  latitude       : %s", cfg.latitude);
    ESP_LOGI(TAG, "  longitude      : %s", cfg.longitude);
    ESP_LOGI(TAG, "  gmt_offset_sec : %s", cfg.gmt_offset_sec);
    ESP_LOGI(TAG, "  ota_manifest_url: %s", cfg.ota_manifest_url);
  }

  // Обновить значения параметров WiFiManager из конфигурации
  load_params_from_config(cfg);

  bool needPortal = f_on_demand || !configOk;

  // Попытка подключения к WiFi (используем credentials из NVS ESP32)
  if (!needPortal && WiFi.status() != WL_CONNECTED)
  {
    ESP_LOGI(TAG, "Attempting WiFi connection using saved credentials...");
    WiFi.begin();
    const unsigned long startAttempt = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - startAttempt) < 10000)
    {
      vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (WiFi.status() != WL_CONNECTED)
    {
      ESP_LOGW(TAG, "WiFi connection failed — starting config portal");
      needPortal = true;
    }
    else
    {
      ESP_LOGI(TAG, "WiFi connected");
      ESP_LOGI(TAG, "WiFi MAC        : %s", WiFi.macAddress().c_str());
    }
  }

  // Запуск блокирующего портала только при необходимости
  if (needPortal)
  {
    ESP_LOGI(TAG, "Starting config portal...");
    apply_custom_ui();
    wm.setSaveParamsCallback(make_save_params_callback(wm));
    wm.setConfigPortalTimeout(PORTAL_TIMEOUT_SEC);
    wm.setDebugOutput(false);
    wm.setConfigPortalBlocking(true); // AP-портал остаётся блокирующим, как раньше
    wm.setWebPortalClientCheck(true); // сохранить прежнее поведение первичной настройки
    wm.setAPClientCheck(false);       // не удерживать портал только по ассоциации WiFi
    wm.startConfigPortal("MeteoStation-AP");
    wm.setBreakAfterConfig(false);    // не наследовать флаг закрытия следующему порталу
  }

  // Прочитать обновлённые параметры из WiFiManager (после портала)
  read_params_into_config(cfg);

  // Проверка введённых значений: невалидный конфиг не сохраняем,
  // иначе станция будет молча работать с неверными координатами/портом/смещением GMT
  const CfgValidate::Error verr = CfgValidate::check(cfg);
  if (verr)
  {
    ESP_LOGE(TAG, "Config not saved, field '%s': %s", verr.field, verr.msg);
    shouldSaveConfig = false;
  }

  // Сохранить пользовательские параметры в NVS
  if (shouldSaveConfig)
  {
    if (!set_config(cfg))
      ESP_LOGE(TAG, "Config not persisted to NVS; old settings will be used after reboot");
    vTaskDelay(pdMS_TO_TICKS(5000));
    shouldSaveConfig = false;
  }
}

// Запуск штатной открытой AP-точки доступа станции (блокирующий режим)
WebConfig::ApPortalResult WebConfig::startApPortal(const std::function<bool()> &onApStarted)
{
  if (wm.getConfigPortalActive() || wm.getWebPortalActive())
  {
    ESP_LOGW(TAG, "AP portal: portal already active");
    shouldSaveConfig = false;
    return ApPortalResult::START_FAILED;
  }

  // Исключить унаследованный AP от предыдущего портала
  if ((WiFi.getMode() & WIFI_AP) != 0)
  {
    WiFi.softAPdisconnect(true);
    if ((WiFi.getMode() & WIFI_AP) != 0)
    {
      ESP_LOGE(TAG, "AP portal: failed to release inherited AP");
      shouldSaveConfig = false;
      return ApPortalResult::START_FAILED;
    }
  }

  PrjCfgData cfg;
  get_config(cfg);

  load_params_from_config(cfg);
  apply_custom_ui();
  wm.setSaveParamsCallback(make_save_params_callback(wm));
  wm.setDebugOutput(false);
  shouldSaveConfig = false;
  wm.setConfigPortalTimeout(PORTAL_TIMEOUT_SEC);
  wm.setConfigPortalBlocking(true);
  wm.setWebPortalClientCheck(true);
  wm.setAPClientCheck(false);        // не удерживать портал только по ассоциации WiFi

  bool apVerified = false;
  bool ackPublished = false;
  wm.setAPCallback([this, &onApStarted, &apVerified, &ackPublished](WiFiManager *) {
    if ((WiFi.getMode() & WIFI_AP) == 0 ||
        WiFi.softAPSSID() != "MeteoStation-AP" ||
        WiFi.softAPIP() != IPAddress(192, 168, 4, 1))
    {
      ESP_LOGE(TAG, "AP portal: verification failed");
      wm.stopConfigPortal();
      return;
    }
    apVerified = true;
    ESP_LOGI(TAG, "AP portal started");
    if (!onApStarted || !onApStarted())
    {
      ESP_LOGE(TAG, "AP portal: ack publish failed, stopping portal");
      wm.stopConfigPortal();
      return;
    }
    ackPublished = true;
  });

  wm.startConfigPortal("MeteoStation-AP", NULL);
  wm.setAPCallback(nullptr);
  wm.setBreakAfterConfig(false);
  wm.setSaveParamsCallback(saveConfigCallback);

  if (!apVerified)
  {
    ESP_LOGE(TAG, "AP portal: start or AP verification failed");
    shouldSaveConfig = false;
    return ApPortalResult::START_FAILED;
  }
  if (!ackPublished)
  {
    ESP_LOGE(TAG, "AP portal: verification failed or ack not published");
    shouldSaveConfig = false;
    return ApPortalResult::ACK_FAILED;
  }

  // Прочитать обновлённые параметры из WiFiManager (после портала)
  read_params_into_config(cfg);

  const CfgValidate::Error verr = CfgValidate::check(cfg);
  if (verr)
  {
    ESP_LOGE(TAG, "Config not saved, field '%s': %s", verr.field, verr.msg);
    shouldSaveConfig = false;
  }
  else if (shouldSaveConfig)
  {
    if (!set_config(cfg))
      ESP_LOGE(TAG, "Config not persisted to NVS; old settings will be used after reboot");
  }
  shouldSaveConfig = false;

  return ApPortalResult::COMPLETED;
}

// Get config from NVS
bool WebConfig::get_config(PrjCfgData &cfg)
{
  return NvsCfg::load(cfg);
}

// Save config to NVS
bool WebConfig::set_config(const PrjCfgData &cfg)
{
  return NvsCfg::save(cfg);
}

// Get WiFi SSID
String WebConfig::getWiFiSSID()
{
  return wm.getWiFiSSID();
}

// Get WiFi password
String WebConfig::getWiFiPass()
{
  return wm.getWiFiPass();
}