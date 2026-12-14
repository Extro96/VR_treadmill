// Host test of the Wi-Fi QR parser (web/qr_wifi.js). Run: node tests/hub/test_wifi_qr.js
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const src = fs.readFileSync(path.join(__dirname, '../../firmware/components/hub_features/web/qr_wifi.js'), 'utf8');
const g = {};
vm.runInNewContext(src, { globalThis: g });
const parse = g.parseWifiQr;

let failures = 0;
function check(name, got, want) {
  const a = JSON.stringify(got), b = JSON.stringify(want);
  if (a !== b) { failures++; console.log(`FAIL ${name}: ${a} != ${b}`); }
}

check('wpa', parse('WIFI:T:WPA;S:Maison;P:secret123;H:false;;'),
      { ssid: 'Maison', password: 'secret123', type: 'WPA', hidden: false });
check('order and case', parse('wifi:s:Box;t:wpa;p:abc12345;;'),
      { ssid: 'Box', password: 'abc12345', type: 'WPA', hidden: false });
check('escapes', parse(String.raw`WIFI:S:My\;Net\:5G;T:WPA;P:p\\a\,s\"s\;;;`),
      { ssid: 'My;Net:5G', password: 'p\\a,s"s;', type: 'WPA', hidden: false });
check('quoted', parse('WIFI:S:"12345678";T:WPA;P:"pa;ss word";;'),
      { ssid: '12345678', password: 'pa;ss word', type: 'WPA', hidden: false });
check('hidden', parse('WIFI:T:WPA;S:Cache;P:motdepasse;H:true;;'),
      { ssid: 'Cache', password: 'motdepasse', type: 'WPA', hidden: true });
check('open network', parse('WIFI:T:nopass;S:Libre;P:;;'),
      { ssid: 'Libre', password: '', type: 'NOPASS', hidden: false });
check('no type', parse('WIFI:S:Libre;;'),
      { ssid: 'Libre', password: '', type: 'NOPASS', hidden: false });
check('missing final ;', parse('WIFI:S:Box;P:abcdefgh'),
      { ssid: 'Box', password: 'abcdefgh', type: 'NOPASS', hidden: false });
check('utf8', parse('WIFI:S:Café Été;T:WPA;P:élan1234;;'),
      { ssid: 'Café Été', password: 'élan1234', type: 'WPA', hidden: false });
check('not wifi', parse('https://example.com'), null);
check('no ssid', parse('WIFI:T:WPA;P:abc;;'), null);
check('not a string', parse(null), null);

if (failures) { console.log(`${failures} failure(s)`); process.exit(1); }
console.log('wifi qr: OK');
