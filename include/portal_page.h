#pragma once
#include <Arduino.h>

// 配网热点没有外网。页面样式、插画及交互直接随固件提供。
namespace portal {
inline String htmlEscape(const String& in)
{
    String o;
    o.reserve(in.length() + 8);
    for (size_t i = 0; i < in.length(); ++i) {
        char c = in[i];
        switch (c) {
            case '&':  o += F("&amp;");  break;
            case '<':  o += F("&lt;");   break;
            case '>':  o += F("&gt;");   break;
            case '"':  o += F("&quot;"); break;
            case '\'': o += F("&#39;");  break;
            default:   o += c;
        }
    }
    return o;
}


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
<div class="row" style="margin-bottom:14px"><h2>连接网络</h2><a href="/settings">显示设置 →</a></div>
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

static const char bpcCard[] = R"HTML(
<style>
#tx{font-variant-numeric:tabular-nums}
#txState{padding:3px 10px;border-radius:20px;font-weight:600;background:var(--field)}
#txState.live{color:#00675c;background:#dcf7ef}
#txState.live:before{content:"";display:inline-block;width:7px;height:7px;background:#008675;border-radius:50%;margin-right:6px;vertical-align:2px}
#txClock{font-size:27px;letter-spacing:.5px}
#txGraph{display:grid;grid-template-columns:repeat(20,minmax(0,1fr));gap:3px;align-items:end;height:40px;margin:12px 0 8px}
#txGraph i{border-radius:3px 3px 1px 1px;background:#cee5e3}
#txGraph .past{background:#409e96}
#txGraph .now{background:#d87812;outline:1px solid #ba5d00;outline-offset:1px}
#txData{margin-top:10px}
#txData .row{flex-wrap:wrap}
#txData .stats{border-top:1px solid var(--line);padding-top:12px;margin-top:12px;font-size:14px}
#wave{display:block;width:100%;height:82px;background:linear-gradient(90deg,#dbeae8 1px,transparent 1px) 0 0/10% 100%,#f3faf9;border-radius:9px;margin:8px 0 3px}
#pulseSave{background:#00766b;color:white;white-space:nowrap}
#pulseSave:disabled{opacity:.5}
#txData b{font-weight:600}
#txData small{font-size:12px}
</style>
<div id="tx">
<div class="row"><h2>BPC 授时信号</h2><small id="txState">正在读取</small></div>
<div id="txData" hidden>
<div class="row"><strong id="txClock"></strong><small id="txHz"></small></div>
<div id="txGraph" aria-hidden="true"></div>
<div class="row"><small id="txSlot"></small><small>每格 1 秒 · 橙色为当前秒</small></div>
<div class="row stats">
<div><small>当前符号</small><br><b id="txSymbol"></b></div>
<div><small>负脉冲宽度</small><br><b id="txWidth"></b></div>
<div><small>载波占空比</small><br><b>49.6%</b></div>
</div>
<div class="row stats"><b>本秒波形</b><small>按 PWM 设置绘制 · 非实测</small></div>
<svg id="wave" viewBox="0 0 1000 82" preserveAspectRatio="none" role="img" aria-label="本秒载波占空比变化">
<rect id="gap" y="0" height="82" fill="#ffebd0"/>
<path id="trace" fill="none" stroke="#00766b" stroke-width="2.5" vector-effect="non-scaling-stroke"/>
</svg>
<div class="row"><small>0 ms</small><small>500 ms</small><small>1 s</small></div>
<div class="row stats"><label for="pulseChoice">负脉冲档位</label><b id="txDuty"></b></div>
<div style="display:flex;gap:8px;margin:8px 0"><select id="pulseChoice"></select><button type="button" id="pulseSave" disabled>保存</button></div>
<small id="pulseHint" role="status">仅改变橙色时段内的占空比，保存后下一秒生效。</small>
</div>
<noscript>请开启 JavaScript 查看实时信号。</noscript>
</div>
<script>
(function(){
 const el=id=>document.getElementById(id), graph=el('txGraph');
 const choice=el('pulseChoice'), save=el('pulseSave'), hint=el('pulseHint');
 const mode=d=>d?(d/256*100).toFixed(1)+'%':'完全关断';
 for(const d of [0,8,12,20,28,36,48,64])choice.add(new Option(mode(d)+(d===20?' · 默认':''),d));
 let dirty=false, saving=false, current=-1;
 choice.onchange=()=>{
   dirty=Number(choice.value)!==current;
   save.disabled=!dirty;
   hint.textContent=dirty?'尚未保存，当前发射设置不变。':'已与设备同步';
 };
 save.onclick=async()=>{
   if(!dirty||saving)return;
   saving=choice.disabled=save.disabled=true;
   hint.textContent='正在保存…';
   const ctl=new AbortController(), timer=setTimeout(()=>ctl.abort(),5000);
   try{
     const r=await fetch('/pulse',{method:'POST',body:new URLSearchParams({token:'@token@',duty:choice.value}),signal:ctl.signal});
     if(!r.ok)throw Error(r.status);
     hint.textContent='已保存，等待下一秒同步';
   }catch(e){
     hint.textContent=e.message==='403'?'页面已过期，请刷新。':'未确认保存，请核对当前档位。';
     dirty=false;
   }finally{clearTimeout(timer);saving=choice.disabled=false}
 };
 for(let i=0;i<20;i++)graph.appendChild(document.createElement('i'));
 function state(text,active){
   el('txState').textContent=text;
   el('txState').className=active?'live':'';
   el('txData').hidden=!active;
 }
 function render(s){
   if(s.state!=='tx'){
     state(({sync:'等待对时',error:'载波初始化失败',stale:'信号未更新'})[s.state]||'状态未知',false);
     return;
   }
   const symbol=s.frame[s.slot], mark=symbol==='-';
   el('txClock').textContent=s.time;
   el('txHz').textContent='载波 '+s.hz/1000+' kHz';
   el('txSlot').textContent='帧进度 '+(s.slot+1)+' / 20';
   el('txSymbol').textContent=mark?'帧起点':symbol;
   el('txWidth').textContent=mark?'无脉冲':(Number(symbol)+1)*100+' ms';
   const ms=mark?0:(Number(symbol)+1)*100, low=72-62*s.duty/127;
   el('gap').setAttribute('width',ms);
   el('trace').setAttribute('d',ms?'M0 10 V'+low+' H'+ms+' V10 H1000':'M0 10 H1000');
   el('txDuty').textContent='当前 · '+mode(s.duty);
   current=s.duty;
   if(!saving){
     if(!dirty)choice.value=String(current);
     else if(Number(choice.value)===current){
       dirty=false;
       save.disabled=true;
       hint.textContent='已与设备同步';
     }else save.disabled=false;
   }
   for(let i=0;i<20;i++){
     const bar=graph.children[i], v=s.frame[i];
     bar.style.height=(v==='-'?4:(Number(v)+1)*10)+'px';
     bar.className=i===s.slot?'now':i<s.slot?'past':'';
   }
   state('发送中',true);
 }
 let busy=false;
 async function poll(){
   if(document.hidden||busy)return;
   busy=true;
   const ctl=new AbortController(), timer=setTimeout(()=>ctl.abort(),3000);
   try{
     const res=await fetch('/bpc',{cache:'no-store',signal:ctl.signal});
     if(!res.ok)throw Error();
     render(await res.json());
   }catch(e){state('连接中断',false)}
   finally{clearTimeout(timer);busy=false}
 }
 document.addEventListener('visibilitychange',poll);
 setInterval(poll,1000);
 poll();
})();
</script>
</section><section>
)HTML";

static const char display[] = R"HTML(
<style>
output{font-size:17px;font-weight:650;color:var(--accent);font-variant-numeric:tabular-nums}
.level{display:flex;align-items:center;gap:8px;font-size:16px}
.level svg{width:20px;height:20px;color:var(--accent)}
input[type=range]{display:block;accent-color:var(--accent);cursor:pointer;background:none;border:0;padding:0;margin:0 0 10px;min-height:40px}
.times{display:grid;grid-template-columns:1fr 1fr;gap:12px;margin:14px 0 8px}
.times label{min-width:0}
input[type=time]{display:block;padding:0 8px;margin-top:6px;text-align:center;font-variant-numeric:tabular-nums}
input[type=checkbox]{appearance:none;-webkit-appearance:none;margin:0;padding:0;min-height:28px;width:48px;background:#adbbbd;flex:none;border:0;border-radius:18px;cursor:pointer}
input[type=checkbox]:before{content:"";display:block;width:22px;height:22px;border-radius:50%;margin:3px;background:white}
input:checked{background:var(--accent)}
input:checked:before{transform:translateX(20px)}
#prefs{margin:0}
#prefs article{border-top:1px solid var(--line);padding-top:16px;margin:0 0 18px}
#prefs small{display:block;font-weight:400}
#prefs strong{display:block;margin-bottom:3px;font-size:16px}
.wifi-title{display:flex;gap:9px;align-items:center;font-size:16px}
.wifi-title svg{color:var(--accent);width:20px;height:20px}
#wifi dl{margin:10px 0 0;font-size:14px}
#wifi .row{padding:7px 0;gap:16px}
#wifi dt{color:var(--muted);flex:none}
#wifi dd{margin:0;text-align:right;overflow-wrap:anywhere;font-variant-numeric:tabular-nums}
#wifi bdi{white-space:pre-wrap;font-weight:600}
[role=status],[role=alert]{background:#e6f9ef;color:var(--accent);padding:10px 12px;margin:0 0 16px;border-radius:10px}
[role=alert]{color:var(--warn);background:#fff0ed}
#add-wifi form{margin-top:14px}
#add-wifi [role=status],#add-wifi [role=alert]{margin:12px 0 0}
#add-wifi .saved-head{border-top:1px solid var(--line);margin-top:18px;padding-top:16px}
#add-wifi .saved-head strong{font-size:15px}
#add-wifi li{display:flex;align-items:center;gap:10px;min-height:44px;font-size:14px}
#add-wifi bdi{white-space:pre-wrap}
#add-wifi .tag{background:#e6f9ef;color:var(--accent);font-size:12px;font-weight:600;padding:2px 8px;border-radius:99px;flex:none}
</style>
<form id="prefs" method="post" action="/settings">
<input type="hidden" name="token" value="@token@">
<div class="row">
<label class="level" for="day"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><circle cx="12" cy="12" r="5"/><path d="M12 1v2m0 18v2M1 12h2m18 0h2M4 4l1.5 1.5m13 13L20 20M4 20l1.5-1.5m13-13L20 4"/></svg>白天亮度</label>
<output for="day">@day@%</output></div>
<input type="range" id="day" name="day" min="1" max="100" value="@day@">
<div class="row">
<label class="level" for="night"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linejoin="round" aria-hidden="true"><path d="M10 3a9 9 0 1 0 11 11A9 9 0 0 1 10 3Z"/></svg>夜间亮度</label>
<output for="night">@night@%</output></div>
<input type="range" id="night" name="night" min="1" max="100" value="@night@">
<article>
<div class="row"><strong>夜间时段</strong><small>北京时间</small></div>
<div class="times">
<label>开始时间<input type="time" required name="start" value="@start@"></label>
<label>结束时间<input type="time" required name="end" value="@end@"></label>
</div>
<small id="period">可跨午夜。起止时间相同时，全天使用白天亮度。</small>
</article>
<article>
<label class="row"><span><strong>状态灯 · GPIO8</strong><small>配网、等待对时时闪烁，对时后熄灭。红色电源灯独立供电。</small></span>
<input type="checkbox" name="led" role="switch" value="1" @led@></label>
@ledTest@
</article>
<button class="primary" type="submit">保存设置</button>
</form>
<script>
(function(){
 var f=document.getElementById('prefs');
 const test=document.getElementById('ledTest');
 if(test)test.onclick=async()=>{
   test.disabled=true;
   try{
     const r=await fetch('/led-test',{method:'POST',body:new URLSearchParams({token:'@token@'})});
     test.textContent=r.ok?'请观察是否闪烁 5 次':r.status===409?'请先开启状态灯并保存':'请刷新后重试';
   }catch(e){test.textContent='连接失败'}
   setTimeout(()=>{test.disabled=false;test.textContent='试灯 5 秒'},5000);
 };
 function update(){
   var a=f.elements.start.value,b=f.elements.end.value;
   document.querySelector('output[for=day]').textContent=f.elements.day.value+'%';
   document.querySelector('output[for=night]').textContent=f.elements.night.value+'%';
   if(a&&b)document.getElementById('period').textContent=a===b?'起止时间相同，全天使用白天亮度。':a+' 至 '+(b<a?'次日 ':'')+b+' 使用夜间亮度。';
 }
 f.addEventListener('input',update);
 update();
})();
</script>
)HTML";

static const char wifiCard[] = R"HTML(</section>
<section id="wifi">
<div class="row"><h2 class="wifi-title">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" aria-hidden="true"><path d="M2 8q10-9 20 0M5 12q7-6 14 0M9 16q3-3 6 0M12 20h.01"/></svg>
Wi-Fi 信息</h2><button class="link" type="button" id="refresh" hidden>刷新</button></div>
<div id="connection" aria-live="polite">)HTML";

static const char wifiRefresh[] = R"HTML(</div>
<script>
(function(){
 if(!window.fetch)return;
 var btn=document.getElementById('refresh');
 btn.hidden=false;
 btn.onclick=async function(){
   btn.disabled=true;
   btn.textContent='刷新中…';
   try{
     var res=await fetch('/connection',{cache:'no-store'});
     if(!res.ok)throw Error();
     document.getElementById('connection').innerHTML=await res.text();
     btn.textContent='刷新';
   }catch(e){btn.textContent='重试'}
   btn.disabled=false;
 };
})();
</script>)HTML";

static const char wifiAddHead[] = R"HTML(</section>
<section id="add-wifi">
<div class="row"><h2>添加 Wi-Fi</h2><small>)HTML";

static const char wifiAddFormPre[] = R"HTML(<form id="wifi-form" method="post" action="/wifi#add-wifi">
<input type="hidden" name="token" value=")HTML";

static const char wifiAddFormMid[] = R"HTML(">
<label for="wifi-ssid">网络名称</label>
<div class="field"><input id="wifi-ssid" name="ssid" value=")HTML";

static const char wifiAddFormPost[] = R"HTML(" placeholder="输入 2.4 GHz Wi-Fi 名称" required maxlength="32" autocomplete="off" autocapitalize="none" spellcheck="false" style="padding-right:13px"></div>
<div class="row"><label for="wifi-pwd">Wi-Fi 密码</label><small>开放网络可留空</small></div>
<div class="field"><input id="wifi-pwd" name="pass" type="password" maxlength="64" autocomplete="off" autocapitalize="none" spellcheck="false"><button type="button" id="wifi-reveal" hidden>显示</button></div>
<button class="primary" type="submit">保存 Wi-Fi</button>
<small class="note">仅支持 2.4 GHz，不切换当前连接；同名网络将更新密码</small>
</form>
<script>
(function(){
 var pwd=document.getElementById('wifi-pwd'),eye=document.getElementById('wifi-reveal');
 if(!pwd||!eye)return;
 eye.hidden=false;
 eye.onclick=function(){
   var show=pwd.type==='password';
   pwd.type=show?'text':'password';
   eye.textContent=show?'隐藏':'显示';
 };
})();
</script>
<div class="saved-head row"><strong>已保存的网络</strong><small>断线或重启后自动尝试</small></div>)HTML";

static const char savedWifiItem[] = R"HTML(<li><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.3" stroke-linecap="round" aria-hidden="true"><path d="M2 8q10-9 20 0M5 12q7-6 14 0M9 16q3-3 6 0M12 20h.01"/></svg><bdi>)HTML";

static const char end[] = "</section></main></body></html>";
}
