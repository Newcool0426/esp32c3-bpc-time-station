#pragma once

// 配网热点没有外网。页面样式、插画及交互直接随固件提供。
namespace portal {
static const char head[] = R"HTML(<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<title>BPC 授时站 · Wi-Fi 设置</title>
<style>
:root{color-scheme:light;--bg:#edf3f3;--card:#fff;--ink:#102d34;--muted:#50696f;--line:#d8e4e5;--field:#f6f9f9;--accent:#006e65;--warn:#ae3939}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.55 system-ui,"Microsoft YaHei",sans-serif}
main{max-width:460px;margin:auto;padding:16px 14px 32px}
header{position:relative;overflow:hidden;border-radius:22px 22px 0 0;background:linear-gradient(120deg,#e3f8ef,#abe6e1);color:#103b40;padding:24px 22px 42px}
header svg{position:absolute;inset:0;width:100%;height:100%}
.brand,h1{position:relative;margin:0}
.brand{font-size:13px;font-weight:600;color:#24685e;letter-spacing:1.5px}
h1{font-size:29px;letter-spacing:-.6px;margin-top:8px}
section{background:var(--card);border-radius:20px;padding:20px;margin-top:14px;box-shadow:0 5px 20px #082e3608}
header+section{position:relative;margin-top:-18px}
h2{font-size:17px;margin:0}
p{margin:8px 0;color:var(--muted);overflow-wrap:anywhere}
.row{display:flex;align-items:center;justify-content:space-between;gap:8px}
label{display:block;font-size:14px;font-weight:600}
input,select,button{font:inherit;font-size:16px;color:inherit;border:0;border-radius:12px;min-height:48px}
input,select{background:var(--field);border:1px solid var(--line);width:100%;padding:0 13px;min-width:0}
select{text-overflow:ellipsis}
:focus-visible{outline:3px solid #32b9ae;outline-offset:2px}
button,summary{cursor:pointer}
button{background:transparent;padding:0 12px;color:var(--accent);font-weight:600}
button:active{opacity:.75}
small,.link,summary,a{font-size:13px}
.link{padding:0;min-height:40px;margin:-9px 0}
small{color:var(--muted);font-weight:400}
.field{position:relative;margin:8px 0 17px}
.field input{padding-right:62px}
.field button{position:absolute;right:2px;top:0;font-size:14px}
.primary{width:100%;font-weight:650;background:#00766c;color:white;min-height:50px}
.note{display:block;text-align:center;margin-top:10px}
ul{padding:0;margin:9px 0 0;list-style:none}
li+li{border-top:1px solid var(--line)}
li summary{display:flex;align-items:center;gap:10px;min-height:51px;list-style:none}
summary::-webkit-details-marker{display:none}
li bdi{flex:1;min-width:0;overflow-wrap:anywhere}
li summary:after{content:"删除";color:var(--warn);padding:10px 0 10px 5px}
details[open] summary:after{content:"取消";color:var(--muted)}
li form{padding-bottom:12px}
li svg{width:18px;height:18px;flex:none;color:var(--accent)}
.danger{color:var(--warn);width:100%;border:1px solid currentColor}
a{display:inline-block;color:var(--accent);padding:10px 0}
@media(max-width:350px){main{padding:8px}section{padding:16px}h1{font-size:25px}}
</style></head><body><main>
<header>
<svg aria-hidden="true" viewBox="0 0 360 160" preserveAspectRatio="xMaxYMid slice">
<defs><path id="pine" d="M0 0l-4 9h2l-4 8h3l-5 9H8l-5-9h3L2 9h2Z"/></defs>
<circle cx="212" cy="54" r="23" fill="#ffdd94"/>
<path d="M160 65h78m67-40h33m-159 0h10" fill="none" stroke="white" stroke-width="3" stroke-linecap="round" opacity=".85"/>
<path fill="#83caca" d="M80 160L206 97 237 107 311 78 360 91V160"/>
<path fill="#4facaa" d="M95 160L186 111 228 121 278 98 360 129V160"/>
<g fill="none" stroke="#11655f" stroke-width="2" stroke-linecap="round">
<path d="M270 111L284 52 298 111M274 93H294M278 78H290L274 93 295 107M278 78L294 93 273 107"/>
<path d="M274 42q-10 10 0 20M294 42q10 10 0 20M268 36q-16 16 0 32M300 36q16 16 0 32M262 30q-22 22 0 44M306 30q22 22 0 44"/>
</g>
<circle cx="284" cy="52" r="8" fill="#ffc675" opacity=".24"/><circle cx="284" cy="52" r="4" fill="#f99236"/>
<g fill="#187e78"><path d="M0 135Q100 114 157 131T251 113Q298 91 360 122V160H0Z"/>
<use href="#pine" x="241" y="99"/><use href="#pine" x="252" y="89"/><use href="#pine" x="323" y="87"/><use href="#pine" x="336" y="95"/><use href="#pine" x="350" y="94"/></g>
</svg>
<p class="brand">BPC 授时站</p><h1>Wi-Fi 设置</h1>
</header><section>
)HTML";

static const char form[] = R"HTML(
<form action="/save" method="post">
<div class="row"><label for="ssid">网络名称</label><button type="button" class="link" id="mode" hidden>手动输入</button></div>
<div class="field"><input id="ssid" name="ssid" list="nets" placeholder="选择或输入 Wi-Fi 名称" required autocomplete="off" autocapitalize="none" spellcheck="false" style="padding-right:12px">
<datalist id="nets">)HTML";

static const char controls[] = R"HTML(</datalist></div>
<div class="row"><label for="pwd">Wi-Fi 密码</label><small>开放网络可留空</small></div>
<div class="field"><input id="pwd" name="pass" type="password" autocomplete="off" autocapitalize="none" spellcheck="false">
<button type="button" id="reveal" hidden>显示</button></div>
<button class="primary" type="submit">连接 Wi-Fi</button>
<small class="note">仅支持 2.4 GHz，连接成功后自动保存</small>
</form>
<script>
(function(){
 var label=document.querySelector('label[for="ssid"]');
 var input=document.getElementById('ssid'),mode=document.getElementById('mode'),
 pwd=document.getElementById('pwd'),eye=document.getElementById('reveal');
 eye.hidden=false;
 eye.onclick=function(){
   var show=pwd.type==='password';
   pwd.type=show?'text':'password';
   eye.textContent=show?'隐藏':'显示';
 };
 var options=document.querySelectorAll('#nets option');
 if(!options.length)return;
 var list=document.createElement('select');
 list.setAttribute('aria-label','附近的 Wi-Fi');
 list.required=true;
 list.add(new Option('选择附近的 Wi-Fi',''));
 for(var i=0;i<options.length;i++)list.add(new Option(options[i].value,options[i].value));
 input.parentNode.insertBefore(list,input);
 input.removeAttribute('list');
 function manual(on){
   list.hidden=list.disabled=on;
   input.hidden=input.disabled=!on;
   list.name=on?'':'ssid';
   label.htmlFor=on?'ssid':'nearby';
   mode.textContent=on?'选择附近网络':'手动输入';
 }
 list.id='nearby';
 mode.hidden=false;
 manual(false);
 mode.onclick=function(){manual(input.hidden);(input.hidden?list:input).focus()};
})();
</script></section>
<section><div class="row"><h2>已保存的网络</h2><small>)HTML";

static const char network[] = R"HTML(<li><details><summary><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" aria-hidden="true"><path d="M2 8q10-9 20 0M5 12q7-6 14 0M9 16q3-3 6 0M12 20h.01"/></svg><bdi>)HTML";

static const char removeForm[] = R"HTML(</bdi></summary>
<form method="post" action="/forget"><input type="hidden" name="ssid" value=")HTML";
static const char confirm[] = R"HTML("><button class="danger" name="confirm" value="yes">确认删除此网络</button></form></details></li>)HTML";

static const char end[] = "</section></main></body></html>";
}
