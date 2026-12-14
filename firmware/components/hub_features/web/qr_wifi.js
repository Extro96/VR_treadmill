// Wi-Fi QR code reader for the hub's Wi-Fi tab, concatenated after jsQR into /qr.js.
// getUserMedia needs HTTPS, the hub is plain HTTP: the user takes a photo instead.
(function (g) {
  // WIFI:T:WPA;S:ssid;P:pass;H:false;;  with \ escaping \ ; , : "
  function parseWifiQr(text) {
    if (typeof text !== 'string' || text.slice(0, 5).toUpperCase() !== 'WIFI:') return null;
    var f = {}, key = '', val = '', inKey = true, quoted = false, i, c;
    for (i = 5; i < text.length; i++) {
      c = text.charAt(i);
      if (c === '\\' && i + 1 < text.length) { c = text.charAt(++i); if (inKey) key += c; else val += c; continue; }
      if (inKey) {
        if (c === ':') { inKey = false; val = ''; quoted = false; }
        else if (c === ';') { if (key === '') break; key = ''; }
        else key += c;
        continue;
      }
      if (c === '"' && val === '' && !quoted) { quoted = true; continue; }
      if (c === '"' && quoted) { quoted = false; continue; }
      if (c === ';' && !quoted) { f[key.toUpperCase()] = val; key = ''; inKey = true; continue; }
      val += c;
    }
    if (!inKey && key) f[key.toUpperCase()] = val; // tolerate a missing final ';'
    if (!f.S) return null;
    var type = (f.T || '').toUpperCase();
    return { ssid: f.S, password: type === 'NOPASS' ? '' : (f.P || ''), type: type || 'NOPASS', hidden: /^true$/i.test(f.H || '') };
  }

  function loadImage(file) {
    return new Promise(function (ok, ko) {
      var url = URL.createObjectURL(file), img = new Image();
      img.onload = function () { URL.revokeObjectURL(url); ok(img); };
      img.onerror = function () { URL.revokeObjectURL(url); ko(new Error('image')); };
      img.src = url;
    });
  }

  // Photos are 12 MP+: scale down before decoding to spare the phone's memory.
  function toCanvas(img, maxSide) {
    var s = Math.min(1, maxSide / Math.max(img.naturalWidth, img.naturalHeight));
    var c = document.createElement('canvas');
    c.width = Math.max(1, Math.round(img.naturalWidth * s));
    c.height = Math.max(1, Math.round(img.naturalHeight * s));
    c.getContext('2d').drawImage(img, 0, 0, c.width, c.height);
    return c;
  }

  function decodeCanvas(c) {
    var native = g.BarcodeDetector ? new g.BarcodeDetector({ formats: ['qr_code'] }).detect(c).then(function (r) {
      return r.length ? r[0].rawValue : null;
    }, function () { return null; }) : Promise.resolve(null);
    return native.then(function (text) {
      if (text || !g.jsQR) return text;
      var d = c.getContext('2d').getImageData(0, 0, c.width, c.height);
      var q = g.jsQR(d.data, c.width, c.height, { inversionAttempts: 'attemptBoth' });
      return q ? q.data : null;
    });
  }

  // Resolves to {ssid, password, type, hidden}; rejects with 'no_qr' or 'not_wifi'.
  function readWifiQr(file) {
    return loadImage(file).then(function (img) {
      return decodeCanvas(toCanvas(img, 1024)).then(function (t) { return t || decodeCanvas(toCanvas(img, 640)); });
    }).then(function (text) {
      if (!text) throw new Error('no_qr');
      var w = parseWifiQr(text);
      if (!w) throw new Error('not_wifi');
      return w;
    });
  }

  g.parseWifiQr = parseWifiQr;
  g.readWifiQr = readWifiQr;
})(typeof window !== 'undefined' ? window : globalThis);
