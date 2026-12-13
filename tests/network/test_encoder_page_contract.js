"use strict";

const assert = require("assert");
const fs = require("fs");
const path = require("path");
const vm = require("vm");

const root = path.resolve(__dirname, "../..");
const html = fs.readFileSync(path.join(root, "firmware/main/web/index.html"), "utf8");
const script = html.match(/<script>\s*([\s\S]*?)<\/script>/i);
const records = fs.readFileSync(path.join(root, "work/encoder-fixture.txt"), "utf8").trim().split(/\r?\n/);
const window = {
    AbortController: AbortController,
    TextDecoder: TextDecoder,
    TextEncoder: TextEncoder,
    performance: { now: function () { return 0; } },
    setTimeout: function () { return 1; },
    clearTimeout: function () {},
    requestAnimationFrame: function () { return 1; },
    cancelAnimationFrame: function () {},
};

assert.ok(script, "The embedded page must contain the monitor client.");
window.window = window;
vm.runInNewContext(script[1], { Array: Array, BigInt: BigInt, Error: Error, JSON: JSON, Math: Math, Number: Number, Object: Object, RegExp: RegExp, Set: Set, String: String, Uint8Array: Uint8Array, window: window });

const parsed = {};
records.forEach(function (record) {
    const separator = record.indexOf(" ");
    assert.ok(separator > 0, "Fixture record needs a label and JSON body.");
    parsed[record.slice(0, separator)] = JSON.parse(record.slice(separator + 1));
});

assert.deepStrictEqual(Object.keys(parsed).sort(), ["EXTREME", "INITIAL", "REAL", "SIMULATED"]);
assert.strictEqual(window.benchMonitor.validateSnapshot(parsed.REAL).source, "REAL");
assert.strictEqual(window.benchMonitor.validateSnapshot(parsed.SIMULATED).source, "SIMULATED");
assert.strictEqual(window.benchMonitor.validateSnapshot(parsed.INITIAL).valid.angle, false);
assert.strictEqual(window.benchMonitor.validateSnapshot(parsed.EXTREME).sample_us, "18446744073709551615");
assert.strictEqual(parsed.REAL.boot_id, "18446744073709551615");
assert.strictEqual(parsed.REAL.speed_mdeg_s, -120000);
assert.strictEqual(parsed.REAL.acceleration_mdeg_s2, 240000);
assert.ok(Buffer.byteLength(JSON.stringify(parsed.REAL), "utf8") <= 2048);
assert.ok(Buffer.byteLength(JSON.stringify(parsed.SIMULATED), "utf8") <= 2048);
assert.ok(Buffer.byteLength(JSON.stringify(parsed.INITIAL), "utf8") <= 2048);
assert.ok(Buffer.byteLength(JSON.stringify(parsed.EXTREME), "utf8") <= 2048);

console.log("encoder to page contract: 12 checks, 0 failed");
