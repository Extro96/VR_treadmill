// Hub de configuration : un seul GET en cours à la fois (3 sessions HTTP côté ESP32).
var R={etat:'/api/onboard',wifi:'/api/wifi',aimant:'/api/magnet',driver:'/api/driver',systeme:'/api/system'},T,busy=0;
function $(i){return document.getElementById(i)}
function msg(t){$('m').textContent=t||''}
function get(u){return fetch(u,{cache:'no-store'}).then(function(r){if(!r.ok)throw r.status;return r.json()})}
function fill(p){document.querySelectorAll('form[data-api="/api/profile"] [name]').forEach(function(e){if(e.name in p)e.value=p[e.name]})}
function mag(j){var l=j.live,r=j.result||{},n=j.target_revolutions||3,d=r.revolutions||0;$('ma_agc').textContent=l?l.agc+' / '+l.agc_max:'-';$('ma_agcm').max=l&&l.agc_max||128;$('ma_agcm').value=l?l.agc:0;$('ma_mag').textContent=l?l.magnitude:'-';$('ma_magm').value=l?l.magnitude:0;$('ma_md').textContent=l?(l.magnet_detected?'oui':'non'):'-';$('ma_revp').max=n;$('ma_revp').value=Math.min(d,n);$('ma_rev').textContent=(+d).toFixed(1)+' / '+n;$('ma_v').textContent=j.running?'Mesure en cours…':(r.verdict_label||r.verdict||'-');$('ma_a').textContent=j.running?'Faites tourner le rouleau':(r.advice_label||r.advice||'-')}
function poll(){var t=location.hash.slice(1)||'etat',u=R[t];clearTimeout(T);if(!u||busy)return;busy=1;get(u).then(function(j){if(t=='aimant')mag(j);else $(t+'_j').textContent=JSON.stringify(j,null,1)},function(e){msg('Erreur '+e)}).then(function(){busy=0;T=setTimeout(poll,t=='etat'?500:t=='aimant'?250:2000)})}
function show(){var t=location.hash.slice(1)||'etat';document.querySelectorAll('section,nav a').forEach(function(e){e.classList.toggle('on',e.id==t||e.getAttribute('href')=='#'+t)});if(t=='tapis'||t=='jeu')get('/api/profile').then(fill,function(e){msg('Erreur '+e)});poll()}
document.querySelectorAll('form').forEach(function(f){f.onsubmit=function(ev){ev.preventDefault();if(f.dataset.confirm&&!confirm(f.dataset.confirm))return;fetch(f.dataset.api,{method:'POST',body:new URLSearchParams(new FormData(f))}).then(function(r){return r.text().then(function(t){msg(r.ok?'OK':'Refusé : '+t)})},function(){msg('Pas de réponse')})}});
$('mag').onclick=function(){fetch('/api/magnet/start',{method:'POST'}).then(function(r){msg(r.ok?'Test lancé':'Refusé '+r.status);poll()})};
onhashchange=show;show();
