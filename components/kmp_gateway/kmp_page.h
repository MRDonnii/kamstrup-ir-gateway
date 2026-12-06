#pragma once
// Single-page web UI for the Kamstrup IR gateway (Danish). Served at "/".

namespace esphome::kmp_gateway {

static const char KMP_PAGE[] = R"KMP(<!DOCTYPE html>
<html lang="da"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="color-scheme" content="light dark">
<title>Vandmåler</title>
<style>
:root{--bg:#eef2f6;--card:#fff;--ink:#0f1b2a;--mut:#5d6b7c;--line:#e3e8ee;--acc:#0a84ff;--acc2:#30b0c7;--ok:#22a06b;--warn:#e8a317;--bad:#e5484d;--sh:0 1px 2px rgba(15,27,42,.06),0 8px 24px rgba(15,27,42,.06)}
@media(prefers-color-scheme:dark){:root{--bg:#0b1118;--card:#141c26;--ink:#e8eef5;--mut:#93a1b3;--line:#233041;--sh:0 1px 2px rgba(0,0,0,.3),0 8px 24px rgba(0,0,0,.25)}}
*{box-sizing:border-box}html,body{margin:0}
body{font:15px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif;background:var(--bg);color:var(--ink);padding:max(16px,env(safe-area-inset-top)) 16px 40px}
.wrap{max-width:860px;margin:0 auto}
header{display:flex;align-items:center;gap:12px;margin:4px 0 18px}
.logo{width:40px;height:40px;border-radius:12px;background:linear-gradient(135deg,var(--acc),var(--acc2));display:grid;place-items:center;color:#fff;flex:none}
h1{font-size:20px;margin:0}.sub{color:var(--mut);font-size:13px}
.pill{margin-left:auto;display:inline-flex;align-items:center;gap:7px;padding:6px 12px;border-radius:999px;background:var(--card);box-shadow:var(--sh);font-size:13px;font-weight:600;white-space:nowrap}
.dot{width:9px;height:9px;border-radius:50%;background:var(--mut)}.dot.ok{background:var(--ok)}.dot.warn{background:var(--warn)}.dot.bad{background:var(--bad)}
.card{background:var(--card);border-radius:20px;box-shadow:var(--sh);padding:18px;margin-bottom:14px}
.hero{background:linear-gradient(135deg,#0a84ff,#30b0c7);color:#fff;position:relative;overflow:hidden}
.hero .k{opacity:.85;font-size:13px;letter-spacing:.06em;text-transform:uppercase;font-weight:600}
.big{font-size:44px;font-weight:750;letter-spacing:-.02em;margin:4px 0 2px;font-variant-numeric:tabular-nums}
.big small{font-size:20px;font-weight:600;opacity:.85;margin-left:4px}
.hero .row{display:flex;flex-wrap:wrap;gap:18px;margin-top:10px;font-size:14px}.hero .row b{font-size:17px;display:block}
.wave{position:absolute;right:-30px;bottom:-40px;width:220px;height:220px;border-radius:50%;background:rgba(255,255,255,.12)}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:10px}
.tile{background:var(--bg);border-radius:14px;padding:12px 14px}
.tile .l{color:var(--mut);font-size:12.5px}.tile .v{font-size:19px;font-weight:650;margin-top:2px;font-variant-numeric:tabular-nums}
h2{font-size:15px;margin:0 0 12px;display:flex;align-items:center;gap:8px}
.btns{display:flex;flex-wrap:wrap;gap:10px}
button{font:inherit;font-weight:600;border:0;border-radius:12px;padding:11px 16px;background:var(--bg);color:var(--ink);cursor:pointer}
button.pri{background:var(--acc);color:#fff}button.dng{color:var(--bad)}
button:disabled{opacity:.5;cursor:default}
input{font:inherit;padding:11px 12px;border-radius:12px;border:1px solid var(--line);background:var(--bg);color:var(--ink);width:100%}
label{display:block;font-size:13px;color:var(--mut);margin:10px 0 5px}
.kv{display:grid;grid-template-columns:auto 1fr;gap:8px 16px;font-size:14px}.kv div:nth-child(odd){color:var(--mut)}
.note{color:var(--mut);font-size:13px;margin-top:10px}
details summary{cursor:pointer;font-weight:600}
.scan{font-family:ui-monospace,Menlo,monospace;font-size:12px;white-space:pre-wrap;word-break:break-word;color:var(--mut);margin-top:10px}
.msg{margin-top:10px;font-size:13.5px}.msg.e{color:var(--bad)}.msg.o{color:var(--ok)}
#login{max-width:380px;margin:12vh auto}
.two{display:grid;grid-template-columns:1fr 1fr;gap:14px}@media(max-width:640px){.two{grid-template-columns:1fr}.big{font-size:38px}}
.hide{display:none!important}
.tabs{display:flex;gap:6px;background:var(--card);box-shadow:var(--sh);border-radius:14px;padding:5px;margin:0 0 14px}
.tabs button{flex:1;background:transparent;padding:9px}.tabs button.on{background:var(--acc);color:#fff}
.chk{display:flex;align-items:center;gap:10px;margin-top:12px;font-size:14px;color:var(--ink)}.chk input{width:20px;height:20px}
.grid2{display:grid;grid-template-columns:1fr 1fr;gap:0 12px}@media(max-width:640px){.grid2{grid-template-columns:1fr}}
progress{width:100%;height:10px;margin-top:10px}
a{color:var(--acc)}
.alrt{background:rgba(229,72,77,.12);border:1px solid rgba(229,72,77,.45);color:var(--ink)}
.alrt h2{color:var(--bad);margin-bottom:6px}
.seg{margin-left:auto;display:inline-flex;background:var(--bg);border-radius:10px;padding:3px;gap:3px}
.seg button{padding:5px 10px;font-size:12.5px;border-radius:8px;background:transparent}
.seg button.on{background:var(--acc);color:#fff}
.bars{display:flex;align-items:flex-end;gap:4px;height:132px;padding:18px 2px 0;margin-top:6px}
.bcol{flex:1;min-width:0;display:flex;flex-direction:column;align-items:center;height:100%;justify-content:flex-end}
.bv{font-size:10.5px;color:var(--mut);margin-bottom:3px;font-variant-numeric:tabular-nums;white-space:nowrap}
.btrack{width:100%;max-width:34px;flex:1;display:flex;align-items:flex-end;justify-content:center}
.bfill{width:100%;border-radius:6px 6px 3px 3px;background:linear-gradient(180deg,var(--acc),var(--acc2));min-height:3px;transition:height .25s}
.bfill.na{background:transparent;border-bottom:2px dashed var(--line);border-radius:0;min-height:2px;height:2px!important}
.bfill.z{opacity:.35;min-height:3px;height:3px!important}
.bl{font-size:10.5px;color:var(--mut);margin-top:5px;font-variant-numeric:tabular-nums}
@media(max-width:520px){.bars.h24 .bv{display:none}.bars.h24 .bcol:nth-child(odd) .bl{visibility:hidden}}
</style></head><body><div class="wrap">

<div id="login" class="card hide">
 <header style="margin-bottom:8px"><div class="logo">💧</div><div><h1>Vandmåler</h1><div class="sub">Log ind for at fortsætte</div></div></header>
 <form id="lf"><label for="pw">Kode</label><input id="pw" type="password" autocomplete="current-password" autofocus>
 <div style="margin-top:14px"><button class="pri" style="width:100%">Log ind</button></div><div id="lmsg" class="msg e"></div></form>
</div>

<div id="app" class="hide">
 <header><div class="logo">💧</div><div><h1>Vandmåler</h1><div class="sub" id="meter">Kamstrup Multical 21</div></div>
  <div class="pill"><span class="dot" id="sdot"></span><span id="stxt">…</span></div></header>

 <div class="tabs"><button class="on" data-t="over">Oversigt</button><button data-t="set">Indstillinger</button></div>
 <div id="t_over">
 <div id="albox" class="card alrt hide"><h2>⚠️ Aktiv måleralarm</h2><div id="altxt"></div></div>
 <div class="card hero"><div class="wave"></div>
  <div class="k">Målerstand</div>
  <div class="big" id="vol">–<small>m³</small></div>
  <div class="row">
   <div><b id="today">–</b>Brugt i dag</div>
   <div><b id="flow">–</b>Flow lige nu</div>
   <div><b id="halrm">–</b>Måleralarmer</div>
   <div><b id="last">–</b>Seneste aflæsning</div>
  </div>
 </div>

 <div class="card">
  <h2>Forbrug <span class="sub" id="chsub" style="font-weight:500;margin-left:4px"></span>
   <span class="seg"><button type="button" class="on" data-cm="h">24 timer</button><button type="button" data-cm="d">7 dage</button></span>
  </h2>
  <div class="bars h24" id="chart"></div>
 </div>

 <div class="card"><h2>Måler</h2><div class="grid" id="regs"></div></div>

 <div class="card"><h2>Handlinger</h2>
   <div class="btns">
    <button class="pri" data-a="read">Aflæs nu</button>
    <button data-a="findir" data-c="Søg efter IR-øjet igen? Det tager op til 5 minutter.">Find IR-øjet</button>
    <button data-a="scan" data-c="Scan alle registre? Det tager et par minutter.">Scan registre</button>
    <button class="dng" data-a="restart" data-c="Genstart gatewayen?">Genstart</button>
   </div>
   <div class="msg" id="amsg"></div>
 </div>
 <div class="card"><h2>Gateway</h2>
  <div class="kv">
   <div>Status</div><div id="g_status">–</div>
   <div>IR-øje</div><div id="g_pins">–</div>
   <div>MQTT</div><div id="g_mqtt">–</div>
   <div>WiFi</div><div id="g_wifi">–</div>
   <div>IP-adresse</div><div id="g_ip">–</div>
   <div>Oppetid</div><div id="g_up">–</div>
   <div>Aflæsninger</div><div id="g_reads">–</div>
   <div>Næste aflæsning</div><div id="g_next">–</div>
   <div>Firmware</div><div id="g_ver">–</div>
  </div>
  <details style="margin-top:14px"><summary>Seneste registerscanning</summary><div class="scan" id="scan">Ingen scanning endnu.</div></details>
  <div class="btns" style="margin-top:14px"><button id="lo">Log ud</button></div>
 </div>
 </div>
 <div id="t_set" class="hide">
 <div class="two">
  <div class="card"><h2>MQTT</h2>
   <form id="mf">
   <label for="m_host">Server (navn eller IP)</label><input id="m_host" required>
   <div class="grid2"><div><label for="m_port">Port</label><input id="m_port" type="number" min="1" max="65535" required></div>
   <div><label for="m_root">Emne-præfiks</label><input id="m_root" required></div></div>
   <div class="grid2"><div><label for="m_user">Brugernavn</label><input id="m_user" autocomplete="off"></div>
   <div><label for="m_pass">Kode</label><input id="m_pass" type="password" autocomplete="new-password" placeholder="uændret"></div></div>
   <label class="chk"><input type="checkbox" id="m_disc"> Opret sensorer i Home Assistant automatisk (discovery)</label>
   <div class="note">Aflæsninger sendes til <b id="m_ex">kamstir/reading/…</b>. Din HA bruger i dag sine egne MQTT-sensorer, så lad discovery være slået fra, ellers får du dem to gange.</div>
   <div class="note" id="m_stat"></div>
   <div style="margin-top:12px"><button class="pri">Gem og genstart</button></div><div class="msg" id="mmsg"></div></form>
  </div>
  <div class="card"><h2>WiFi og netværk</h2>
   <form id="wf">
   <div class="kv" style="margin-bottom:6px"><div>Forbundet til</div><div id="w_cur">–</div><div>IP-adresse</div><div id="w_ip">–</div><div>MAC</div><div id="w_mac">–</div></div>
   <label for="w_ssid">Netværk (SSID)</label><input id="w_ssid" autocomplete="off">
   <label for="w_pass">WiFi-kode</label><input id="w_pass" type="password" autocomplete="new-password" placeholder="uændret">
   <label class="chk"><input type="checkbox" id="w_static"> Fast IP-adresse</label>
   <div id="w_sbox" class="grid2">
    <div><label for="w_sip">IP-adresse</label><input id="w_sip" placeholder="192.168.1.120"></div>
    <div><label for="w_gw">Gateway</label><input id="w_gw" placeholder="192.168.1.1"></div>
    <div><label for="w_mask">Netmaske</label><input id="w_mask" placeholder="255.255.255.0"></div>
    <div><label for="w_dns1">DNS 1</label><input id="w_dns1" placeholder="som gateway"></div>
    <div><label for="w_dns2">DNS 2</label><input id="w_dns2" placeholder="valgfri"></div>
   </div>
   <div class="note">Kan den ikke komme på nettet, laver den efter 1 minut sit eget WiFi "Kamstrup-IR opsaetning". Siden findes så på 192.168.4.1. Virker en fast IP ikke i 5 minutter, går den tilbage til automatisk IP.</div>
   <div class="msg e" id="w_warn"></div>
   <div style="margin-top:12px"><button class="pri">Gem og genstart</button></div><div class="msg" id="wmsg"></div></form>
  </div>
 </div>
 <div class="two">
  <div class="card"><h2>Aflæsning</h2>
   <label for="iv">Aflæs hvert (minutter)</label>
   <div style="display:flex;gap:10px"><input id="iv" type="number" min="1" max="1440" step="1"><button id="ivb">Gem</button></div>
   <div class="note">Hyppige aflæsninger bruger lidt af målerens batteri. 15 minutter er standard. Der sendes til MQTT ved hver aflæsning.</div>
   <div class="msg" id="ivmsg"></div>
   <label for="ntp">Tidsserver (NTP)</label>
   <div style="display:flex;gap:10px"><input id="ntp" placeholder="pool.ntp.org (standard)"><button id="ntpb">Gem</button></div>
   <div class="note">Uret bruges til "brugt i dag" og starttid. Ur nu: <b id="clk">–</b></div>
   <div class="msg" id="ntpmsg"></div>
  </div>
  <div class="card"><h2>Skift kode til siden</h2>
   <form id="pf"><label for="op">Nuværende kode</label><input id="op" type="password" autocomplete="current-password">
   <label for="np">Ny kode (mindst 6 tegn)</label><input id="np" type="password" autocomplete="new-password">
   <label for="np2">Gentag ny kode</label><input id="np2" type="password" autocomplete="new-password">
   <div style="margin-top:12px"><button class="pri">Skift kode</button></div><div class="msg" id="pmsg"></div></form>
  </div>
 </div>
 <div class="two">
  <div class="card"><h2>Firmware</h2>
   <div class="note" style="margin-top:0">Kører version <b id="f_ver">–</b>. Vælg en <b>.ota.bin</b>-fil for at opdatere.</div>
   <input id="f_file" type="file" accept=".bin" style="margin-top:12px">
   <div style="margin-top:12px"><button class="pri" id="f_btn">Opdatér firmware</button></div>
   <progress id="f_prog" class="hide" max="100" value="0"></progress><div class="msg" id="fmsg"></div>
  </div>
  <div class="card"><h2>Avanceret</h2>
   <div class="note" style="margin-top:0">Aflæsningerne kan hentes som JSON uden login på <a href="/kamst-ir/api/read" target="_blank">/kamst-ir/api/read</a> (samme adresse som den originale firmware).</div>
   <div class="btns" style="margin-top:14px"><button class="dng" id="fr">Nulstil til fabriksindstillinger</button></div>
   <div class="note">Sletter gemte indstillinger (MQTT, WiFi, fast IP, kode, interval og IR-ben) og går tilbage til de indbyggede.</div>
   <div class="msg" id="frmsg"></div>
  </div>
 </div>
 </div>
</div>
</div>
<script>
const $=id=>document.getElementById(id);
const nf=(v,d)=>Number(v).toLocaleString('da-DK',{minimumFractionDigits:d,maximumFractionDigits:d});
const ago=s=>s==null?'aldrig':s<60?'lige nu':s<3600?Math.round(s/60)+' min siden':s<86400?Math.round(s/3600)+' t siden':Math.round(s/86400)+' d siden';
const dur=s=>{const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return(d?d+' d ':'')+(h?h+' t ':'')+m+' min'};
const fmtDate=v=>{const s=String(v).padStart(6,'0');return s.slice(4,6)+'-'+s.slice(2,4)+'-20'+s.slice(0,2)};
const units={'m3':'m³','l/h':'l/t','C':'°C','h':'timer'};
let timer=null,chartMode='h',lastState=null;
function drawChart(s){
 if(!s)return;const isH=chartMode=='h',arr=(isH?s.hist_h:s.hist_d)||[];
 const el=$('chart');el.className='bars'+(isH?' h24':'');
 if(!arr.length){el.innerHTML='<div class="note">Venter på tidsserver og første aflæsning…</div>';$('chsub').textContent='';return}
 let max=1,sum24=0,has24=false;
 for(const x of (s.hist_h||[]))if(x.l!=null){sum24+=x.l;has24=true}
 for(const x of arr)if(x.l!=null&&x.l>max)max=x.l;
 const yd=s.hist_d&&s.hist_d.length>=2?s.hist_d[s.hist_d.length-2].l:null;
 $('chsub').textContent=(has24?'24 t: '+nf(sum24,0)+' L':'')+(yd!=null?(has24?' · ':'')+'I går: '+nf(yd,0)+' L':'');
 let h='';
 for(let i=0;i<arr.length;i++){
  const x=arr[i],lbl=isH?x.h:x.d,v=x.l;
  const cls=v==null?'bfill na':v===0?'bfill z':'bfill';
  const pct=v&&v>0?Math.max(6,Math.round(v/max*100)):0;
  const top=v!=null&&(v>0||!isH||i===arr.length-1)?(v+' L'):'';
  const tip=(isH?'Kl. '+lbl+':00':lbl)+': '+(v==null?'ingen data endnu':nf(v,0)+' liter');
  h+='<div class="bcol" title="'+tip+'"><div class="bv">'+(isH?(v>0?v:''):top)+'</div><div class="btrack"><div class="'+cls+'" style="height:'+pct+'%"></div></div><div class="bl">'+lbl+'</div></div>';
 }
 el.innerHTML=h;
}
async function api(p,opt){const r=await fetch(p,Object.assign({credentials:'same-origin'},opt||{}));if(r.status==401&&p!='/api/login'){show(false);throw new Error('login')}let j={};try{j=await r.json()}catch(e){}if(!r.ok)throw new Error(j.error||('Fejl '+r.status));return j}
function show(app){$('app').classList.toggle('hide',!app);$('login').classList.toggle('hide',app);if(app){refresh();clearInterval(timer);timer=setInterval(refresh,3000)}else{clearInterval(timer);$('pw').focus()}}
function post(p,params){return api(p+'?'+new URLSearchParams(params),{method:'POST'})}
function render(s){
 lastState=s;
 const R={};for(const r of s.regs)R[r.k]=r;
 const v=R.volume&&R.volume.v;$('vol').innerHTML=(v!=null?nf(v,3):'–')+'<small>m³</small>';
 $('today').textContent=s.today!=null?nf(s.today,0)+' liter':'–';
 $('flow').textContent=R.flow&&R.flow.v!=null?nf(R.flow.v,0)+' l/t':'–';
 $('halrm').textContent=s.alarm_ok===null?'–':s.alarm_ok?'Ingen':('⚠️ '+s.alarm_txt);
 $('last').textContent=ago(s.last);
 if(s.alarm_ok===false){
  const b=s.alarm_bits||0,d=[];
  if(b&1)d.push('<b>Tør måler (DRY):</b> Målerøret er ikke helt fyldt med vand.');
  if(b&2)d.push('<b>Baglæns vandstrøm (REVERSE):</b> Vandet løber den forkerte vej gennem måleren.');
  if(b&4)d.push('<b>Lækage (LEAK):</b> Vandet har ikke stået helt stille i mindst 1 sammenhængende time de seneste 24 timer (tjek fx løbende toilet eller dryppende hane).');
  if(b&8)d.push('<b>Rørsprængning (BURST):</b> Meget højt vandforbrug uafbrudt i over 30 minutter.');
  $('altxt').innerHTML=d.join('<br>')||s.alarm_txt;$('albox').classList.remove('hide');
 }else $('albox').classList.add('hide');
 drawChart(s);
 const st=s.status||'';const bad=s.alarm_ok===false||/ingen svar|ikke fundet|fejl|intet svar/i.test(st);const busy=s.busy!='';
 $('sdot').className='dot '+(bad?'bad':busy?'warn':'ok');$('stxt').textContent=s.alarm_ok===false?('Alarm: '+s.alarm_txt):(st||'–');
 if(s.meter)$('meter').textContent='Kamstrup Multical 21 · '+s.meter.replace(/^Type [^·]*· ?/,'');
 let h='';for(const r of s.regs){if(r.k=='volume')continue;if(r.k=='leak_burst'){const ok=s.alarm_ok!==false;const av=s.alarm_ok===null?'–':(s.alarm_txt||'Ingen');h+='<div class="tile"><div class="l">Aktive alarmer</div><div class="v" style="color:var('+(s.alarm_ok===null?'--ink':ok?'--ok':'--bad')+')">'+av+'</div></div>';continue}let val='–';if(r.v!=null){val=/date/.test(r.k)?fmtDate(r.v):nf(r.v,r.k=='hourcounter'||r.k=='infoevent'?0:Number(r.v)%1?1:0)+' '+(units[r.u]||r.u||'')}h+='<div class="tile"><div class="l">'+r.n+'</div><div class="v">'+val+'</div></div>'}
 $('regs').innerHTML=h;
 $('g_status').textContent=st;$('g_pins').textContent=s.pins||'–';$('g_mqtt').textContent=s.mqtt?'Forbundet':'Ikke forbundet';
 $('g_wifi').textContent=s.rssi!=null?s.rssi+' dBm':'–';$('g_ip').textContent=s.ip||'–';$('g_up').textContent=dur(s.uptime);
 $('g_reads').textContent=s.ok+' gode, '+s.fail+' uden svar, '+s.glitch+' fejlværdier afvist';
 $('g_next').textContent=busy?({read:'aflæser nu',scan:'scanner',search:'søger efter IR-øjet'}[s.busy]):s.next!=null?(s.next<=0?'om lidt':'om '+dur(s.next)):'–';
 $('g_ver').textContent=s.version||'–';$('f_ver').textContent=s.version||'–';
 if(s.scan)$('scan').textContent=s.scan.split('; ').join('\n');
 if(document.activeElement!==$('iv'))$('iv').value=Math.round(s.interval/60);
 document.querySelectorAll('[data-a]').forEach(b=>b.disabled=busy&&b.dataset.a!='restart');
}
async function refresh(){try{render(await api('/api/state'));if(!$('t_set').classList.contains('hide'))loadSet()}catch(e){}}
$('lf').onsubmit=async e=>{e.preventDefault();$('lmsg').textContent='';try{await post('/api/login',{pw:$('pw').value});$('pw').value='';show(true)}catch(x){$('lmsg').textContent=x.message}};
document.querySelectorAll('[data-a]').forEach(b=>b.onclick=async()=>{if(b.dataset.c&&!confirm(b.dataset.c))return;const m=$('amsg');m.className='msg';try{await post('/api/action',{do:b.dataset.a});m.className='msg o';m.textContent=b.dataset.a=='restart'?'Genstarter… siden kommer igen om lidt.':'Sat i gang.';setTimeout(refresh,600)}catch(x){m.className='msg e';m.textContent=x.message}});
$('ivb').onclick=async()=>{const m=$('ivmsg');try{await post('/api/action',{do:'interval',value:Math.round($('iv').value*60)});m.className='msg o';m.textContent='Interval gemt.'}catch(x){m.className='msg e';m.textContent=x.message}};
$('pf').onsubmit=async e=>{e.preventDefault();const m=$('pmsg');m.className='msg e';if($('np').value!==$('np2').value){m.textContent='De to nye koder er ikke ens';return}try{await post('/api/password',{old:$('op').value,new:$('np').value});m.className='msg o';m.textContent='Koden er skiftet.';$('pf').reset()}catch(x){m.textContent=x.message}};
function waitBack(m,txt){m.className='msg o';m.textContent=txt;clearInterval(timer);let n=0;setTimeout(function poll(){fetch('/api/state',{credentials:'same-origin',cache:'no-store'}).then(r=>{if(r.status==200||r.status==401)location.reload();else throw 0}).catch(()=>{if(++n<90)setTimeout(poll,2000);else{m.className='msg e';m.textContent='Gatewayen svarer ikke. Har du skiftet netværk eller IP, så find den på den nye adresse.'}})},6000)}
document.querySelectorAll('.tabs button').forEach(b=>b.onclick=()=>{document.querySelectorAll('.tabs button').forEach(x=>x.classList.toggle('on',x==b));$('t_over').classList.toggle('hide',b.dataset.t!='over');$('t_set').classList.toggle('hide',b.dataset.t!='set');if(b.dataset.t=='set')loadSet()});
document.querySelectorAll('[data-cm]').forEach(b=>b.onclick=()=>{chartMode=b.dataset.cm;document.querySelectorAll('[data-cm]').forEach(x=>x.classList.toggle('on',x==b));drawChart(lastState)});
function setv(id,v){const e=$(id);if(document.activeElement!==e)e.value=v==null?'':v}
async function loadSet(){try{const s=await api('/api/settings');const m=s.mqtt,w=s.wifi;
 setv('m_host',m.host);setv('m_port',m.port);setv('m_root',m.root);setv('m_user',m.user);$('m_pass').placeholder=m.has_pass?'uændret':'(indbygget)';$('m_disc').checked=m.discovery;
 $('m_ex').textContent=m.root+'/reading/volume';$('m_stat').textContent=(m.connected?'Forbundet til '+m.host+':'+m.port:'Ikke forbundet til '+m.host+':'+m.port)+(m.drops?' · '+m.drops+' afbrydelser siden start':'');
 $('w_cur').textContent=(w.ssid||'–')+(w.rssi?' ('+w.rssi+' dBm)':'');$('w_ip').textContent=w.cur_ip||'–';$('w_mac').textContent=s.mac;setv('w_ssid',w.ssid);
 $('w_static').checked=w.static;setv('w_sip',w.ip);setv('w_gw',w.gw);setv('w_mask',w.mask||'255.255.255.0');setv('w_dns1',w.dns1);setv('w_dns2',w.dns2);$('w_sbox').classList.toggle('hide',!w.static);
 setv('ntp',s.ntp);$('clk').textContent=s.clock||'ikke sat endnu';
 $('w_warn').textContent=w.static_failed?'Den faste IP virkede ikke – kører på automatisk IP indtil genstart.':''}catch(e){}}
$('ntpb').onclick=async()=>{const m=$('ntpmsg');try{await post('/api/ntp',{server:$('ntp').value.trim()});waitBack(m,'Gemt – genstarter…')}catch(x){m.className='msg e';m.textContent=x.message}};
$('w_static').onchange=()=>$('w_sbox').classList.toggle('hide',!$('w_static').checked);
$('mf').onsubmit=async e=>{e.preventDefault();const m=$('mmsg');if(!confirm('Gem MQTT-indstillinger og genstart?'))return;try{await post('/api/mqtt',{host:$('m_host').value.trim(),port:$('m_port').value,root:$('m_root').value.trim(),user:$('m_user').value,pass:$('m_pass').value,discovery:$('m_disc').checked?1:0});waitBack(m,'Gemt – genstarter…')}catch(x){m.className='msg e';m.textContent=x.message}};
$('wf').onsubmit=async e=>{e.preventDefault();const m=$('wmsg');if(!confirm('Gem netværk og genstart? Med forkerte værdier kan gatewayen forsvinde fra nettet (den laver så sit eget WiFi).'))return;try{await post('/api/wifi',{ssid:$('w_ssid').value.trim(),pass:$('w_pass').value,static:$('w_static').checked?1:0,ip:$('w_sip').value.trim(),gw:$('w_gw').value.trim(),mask:$('w_mask').value.trim(),dns1:$('w_dns1').value.trim(),dns2:$('w_dns2').value.trim()});waitBack(m,'Gemt – genstarter…')}catch(x){m.className='msg e';m.textContent=x.message}};
$('f_btn').onclick=()=>{const f=$('f_file').files[0],m=$('fmsg');if(!f){m.className='msg e';m.textContent='Vælg en fil først';return}if(!confirm('Opdatér firmware med '+f.name+'?'))return;
 const x=new XMLHttpRequest();x.open('POST','/api/update');x.setRequestHeader('Content-Type','application/octet-stream');$('f_prog').classList.remove('hide');m.className='msg';m.textContent='Sender…';
 x.upload.onprogress=e=>{if(e.lengthComputable)$('f_prog').value=e.loaded*100/e.total};
 x.onload=()=>{let j={};try{j=JSON.parse(x.responseText)}catch(e){}if(x.status==200)waitBack(m,'Firmware lagt ind – genstarter…');else{m.className='msg e';m.textContent=j.error||('Fejl '+x.status)}};
 x.onerror=()=>{m.className='msg e';m.textContent='Forbindelsen blev afbrudt'};x.send(f)};
$('fr').onclick=async()=>{if(!confirm('Nulstil ALLE indstillinger til fabriksindstillinger?')||!confirm('Er du sikker? Koden bliver også nulstillet.'))return;const m=$('frmsg');try{await post('/api/action',{do:'factory'});waitBack(m,'Nulstiller og genstarter…')}catch(x){m.className='msg e';m.textContent=x.message}};
$('lo').onclick=async()=>{try{await api('/api/logout',{method:'POST'})}catch(e){}show(false)};
fetch('/api/state',{credentials:'same-origin'}).then(r=>show(r.ok)).catch(()=>show(false));
</script></body></html>)KMP";

}  // namespace esphome::kmp_gateway
