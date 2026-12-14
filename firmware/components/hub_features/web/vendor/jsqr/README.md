# jsQR 1.4.0 (vendored)

QR code decoder used by the hub's Wi-Fi tab as a fallback when the browser
has no `BarcodeDetector` (iPhone, Firefox). Served lazily as part of `/qr.js`,
never from a CDN: the hub page is served offline from the setup AP.

- Source: npm package `jsqr@1.4.0`, file `dist/jsQR.js` (https://github.com/cozmo/jsQR)
- License: Apache License 2.0, see `LICENSE` in this folder (unmodified upstream text)
- Modification: minified only, with `npx terser@5 dist/jsQR.js -c passes=2 -m --comments false`
