/*
 * Tallyfox Studio - built-in web controller (served at http://<host>:8088/)
 */
#pragma once
#include <string>

inline const std::string &webControllerHtml()
{
	static const std::string html = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Tallyfox Web Controller</title>
<style>
:root{--bg:#1b1d21;--panel:#25282e;--line:#33373e;--txt:#e6e8eb;--mut:#8b919a;--pgm:#d62d2d;--pvw:#2ea043;--ovl:#e08a1e;--acc:#3b82f6}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--txt);font:14px/1.3 system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
header{display:flex;align-items:center;gap:12px;padding:10px 14px;background:var(--panel);border-bottom:1px solid var(--line)}
header h1{font-size:15px;margin:0;font-weight:600;letter-spacing:.02em}
.pill{padding:3px 8px;border-radius:999px;background:var(--line);color:var(--mut);font-size:12px}
.pill.on{background:var(--pgm);color:#fff}
main{padding:14px;display:grid;gap:14px}
.row{display:flex;flex-wrap:wrap;gap:8px}
button{appearance:none;border:1px solid var(--line);background:var(--panel);color:var(--txt);padding:12px 16px;border-radius:6px;font:inherit;font-weight:600;cursor:pointer;min-width:84px}
button:active{transform:translateY(1px)}
button.big{padding:18px 26px;font-size:16px}
button.cut{background:#3a3f47}button.fade{background:var(--acc);border-color:var(--acc)}
button.ftb.on{background:#000;border-color:var(--pgm);color:var(--pgm)}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:8px}
.inp{border:2px solid var(--line);border-radius:8px;background:var(--panel);padding:10px;cursor:pointer;user-select:none}
.inp .n{color:var(--mut);font-size:12px}.inp .t{font-weight:600;margin-top:2px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.inp.pvw{border-color:var(--pvw)}.inp.pgm{border-color:var(--pgm)}
.inp .ov{display:flex;gap:4px;margin-top:8px}
.inp .ov span{flex:1;text-align:center;border:1px solid var(--line);border-radius:4px;padding:4px 0;font-size:12px}
.inp .ov span.on{background:var(--ovl);border-color:var(--ovl);color:#111}
h2{font-size:12px;text-transform:uppercase;letter-spacing:.08em;color:var(--mut);margin:0 0 6px}
#msg{color:var(--mut);font-size:12px;margin-left:auto}
.inp .ov span.hp{flex:0 0 26px}.inp .ov span.hp.on{background:#c98a12;border-color:#f0b43c;color:#111}
button.trig.off{opacity:.45}button.trig small{display:block;color:var(--mut);font-weight:400;font-size:11px}
</style></head><body>
<header><h1>Tallyfox</h1><span id="rec" class="pill">REC</span><span id="str" class="pill">LIVE</span><span id="ext" class="pill">EXT</span><span id="msg"></span></header>
<main>
<section><h2>Transition</h2><div class="row">
<button class="big cut" onclick="fn('Cut')">CUT</button>
<button class="big fade" onclick="fn('Transition1')" id="t1">T1</button>
<button class="big" onclick="fn('Transition2')" id="t2">T2</button>
<button class="big" onclick="fn('Transition3')" id="t3">T3</button>
<button class="big" onclick="fn('Transition4')" id="t4">T4</button>
<button class="big ftb" id="ftb" onclick="fn('FadeToBlack')">FTB</button>
</div></section>
<section><h2>Overlays</h2><div class="row" id="ovl"></div></section>
<section><h2>Triggers</h2><div class="row" id="trig"></div></section>
<section><h2>Inputs <span style="text-transform:none;letter-spacing:0">(tap = preview, double-tap = cut)</span></h2><div class="grid" id="inputs"></div></section>
</main>
<script>
let state=null,lastTap={};
function fn(name,params){const q=new URLSearchParams(Object.assign({Function:name},params||{}));
 fetch('/api/?'+q).then(r=>r.text()).then(t=>{document.getElementById('msg').textContent=name+': '+t;poll()}).catch(e=>{document.getElementById('msg').textContent='offline'})}
function tap(n){const now=Date.now();if(lastTap[n]&&now-lastTap[n]<350){fn('CutDirect',{Input:n});lastTap[n]=0}else{fn('PreviewInput',{Input:n});lastTap[n]=now}}
function poll(){fetch('/api').then(r=>r.text()).then(t=>{const d=new DOMParser().parseFromString(t,'text/xml');render(d)}).catch(()=>{document.getElementById('msg').textContent='offline'})}
function txt(d,s){const e=d.querySelector(s);return e?e.textContent:''}
function render(d){
 const pv=txt(d,'preview'),pg=txt(d,'active');
 const ovs=[...d.querySelectorAll('overlays > overlay')].map(o=>o.textContent);
 const box=document.getElementById('inputs');box.innerHTML='';
 d.querySelectorAll('inputs > input').forEach(i=>{if(i.getAttribute('key')==='openmix-status')return;const n=i.getAttribute('number');
  const el=document.createElement('div');el.className='inp'+(n===pg?' pgm':n===pv?' pvw':'');
  el.innerHTML='<div class="n">'+n+' · '+i.getAttribute('type')+'</div><div class="t"></div><div class="ov"></div>';
  el.querySelector('.t').textContent=i.getAttribute('title');
  const ov=el.querySelector('.ov');
  for(let c=1;c<=ovs.length;c++){const s=document.createElement('span');s.textContent=c;if(ovs[c-1]===n)s.className='on';
   s.onclick=ev=>{ev.stopPropagation();fn('OverlayInput'+c,{Input:n})};ov.appendChild(s)}
  const hp=document.createElement('span');hp.textContent='🎧';hp.title='Headphones';
  hp.className='hp'+(i.getAttribute('solo')==='True'?' on':'');hp.onclick=ev=>{ev.stopPropagation();fn('Solo',{Input:n})};ov.appendChild(hp);
  el.onclick=()=>tap(n);box.appendChild(el)});
 const ob=document.getElementById('ovl');ob.innerHTML='';
 ovs.forEach((v,ix)=>{const b=document.createElement('button');b.textContent='OVL '+(ix+1)+(v?' ('+v+')':'');
  if(v)b.style.background='var(--ovl)',b.style.color='#111';b.onclick=()=>fn('OverlayInput'+(ix+1)+(v?'Out':''));ob.appendChild(b)});
 d.querySelectorAll('transitions > transition').forEach(t=>{const b=document.getElementById('t'+t.getAttribute('number'));
  if(b)b.textContent=t.getAttribute('effect')+' '+t.getAttribute('duration')});
 const tb=document.getElementById('trig');tb.innerHTML='';
 d.querySelectorAll('triggers > trigger').forEach(t=>{const b=document.createElement('button');
  b.className='trig'+(t.getAttribute('enabled')==='True'?'':' off');b.textContent=t.textContent;
  const sm=document.createElement('small');sm.textContent='#'+t.getAttribute('number')+(t.getAttribute('input')?' · input '+t.getAttribute('input'):'');
  b.appendChild(sm);b.onclick=()=>fn('FireTrigger',{Value:t.getAttribute('number')});tb.appendChild(b)});
 tb.parentElement.style.display=tb.children.length?'':'none';
 document.getElementById('ftb').classList.toggle('on',txt(d,'fadeToBlack')==='True');
 document.getElementById('rec').classList.toggle('on',txt(d,'recording')==='True');
 document.getElementById('str').classList.toggle('on',txt(d,'streaming')==='True');
 document.getElementById('ext').classList.toggle('on',txt(d,'external')==='True');
}
poll();setInterval(poll,700);
</script></body></html>)HTML";
	return html;
}
