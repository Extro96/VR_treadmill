"use strict";

const assert = require("assert");
const fs = require("fs");
const path = require("path");
const vm = require("vm");

const root = path.resolve(__dirname, "../..");
const html = fs.readFileSync(path.join(root, "firmware/main/web/index.html"), "utf8");
const match = html.match(/<script>\s*([\s\S]*?)<\/script>/i);

assert.ok(match, "The diagnostic page must contain its client script.");

const window = {
    AbortController: AbortController,
    TextEncoder: TextEncoder,
    TextDecoder: TextDecoder,
    performance: { now: function () { return 1000; } },
    setTimeout: function () { return 1; },
    clearTimeout: function () {},
    requestAnimationFrame: function () { return 1; },
    cancelAnimationFrame: function () {},
};
window.window = window;
vm.runInNewContext(match[1], { window: window, Set: Set, BigInt: BigInt, Error: Error, Number: Number, String: String, Object: Object, Array: Array, Math: Math, RegExp: RegExp, JSON: JSON, Uint8Array: Uint8Array });

const api = window.benchMonitor;

function snapshot(overrides) {
    const value = {
        schema: 1,
        source: "SIMULATED",
        boot_id: "18446744073709551615",
        sequence: 1,
        sample_us: "1000000",
        published_us: "1000100",
        speed_center_us: "999000",
        acceleration_center_us: "998000",
        sample_age_us: 100,
        sample_dt_us: 10000,
        i2c_duration_us: 200,
        diagnostic_age_us: 150,
        raw: { angle: 4095, status: 39, agc: 128, magnitude: 65535 },
        angle_mdeg: 359999,
        speed_mdeg_s: -2147483648,
        acceleration_mdeg_s2: 2147483647,
        valid: { angle: true, speed: true, acceleration: true },
        magnet_ok: true,
        phase: "ACCELERATING",
        phase_counts: { stopped: 0, steady: 1, accelerating: 2, decelerating: 3, reversing: 4, invalid: 5 },
        last_phase_us: "1000000",
        counters: { i2c_error: 0, diagnostic_error: 0, missed_deadline: 0, publish_drop: 0, http_reject: 0, json_overflow: 0, wifi_reconnect: 0 },
        wifi: { state: "READY", ipv4: "192.168.1.1" },
    };
    return Object.assign(value, overrides || {});
}

assert.strictEqual(api.validateSnapshot(snapshot()).source, "SIMULATED");
assert.throws(function () { api.validateSnapshot(snapshot({ source: "fixture" })); }, /Source/);
assert.throws(function () { api.validateSnapshot(snapshot({ boot_id: "18446744073709551616" })); }, /uint64/);
assert.throws(function () { api.validateSnapshot(snapshot({ speed_mdeg_s: null })); }, /Valeur manquante/);
assert.throws(function () { api.validateSnapshot(snapshot({ valid: { angle: true, speed: true, acceleration: false }, magnet_ok: false, acceleration_center_us: null, acceleration_mdeg_s2: null })); }, /Vitesse incohérente/);
assert.throws(function () { api.validateSnapshot(snapshot({ wifi: { state: "READY", ipv4: "1234567890123456" } })); }, /IPv4/);
assert.strictEqual(api.validateSnapshot(snapshot({ sample_us: "0", published_us: "0", speed_center_us: null, acceleration_center_us: null, sample_age_us: null, sample_dt_us: null, i2c_duration_us: null, diagnostic_age_us: null, raw: { angle: null, status: null, agc: null, magnitude: null }, angle_mdeg: null, speed_mdeg_s: null, acceleration_mdeg_s2: null, valid: { angle: false, speed: false, acceleration: false }, magnet_ok: null, phase: "WARMUP" })).sequence, 1);
assert.throws(function () { api.validateSnapshot(snapshot({ published_us: "999999" })); }, /published_us/);
assert.throws(function () { api.validateSnapshot(snapshot({ speed_center_us: "1000001" })); }, /speed_center_us/);
assert.throws(function () { api.validateSnapshot(snapshot({ acceleration_center_us: "1000001" })); }, /acceleration_center_us/);

const state = api.createState(0);
assert.strictEqual(api.applySnapshot(state, snapshot(), 1000, 20), true);
assert.strictEqual(api.snapshotAge(state, 1100), 120.1);
assert.strictEqual(api.applySnapshot(state, snapshot(), 1200, 20), false, "Duplicate snapshots must not refresh the received date.");
assert.strictEqual(state.lastReceived, 1000);
assert.strictEqual(api.applySnapshot(state, snapshot({ sequence: 0 }), 1300, 20), false, "An older sequence must be rejected.");
assert.strictEqual(api.applySnapshot(state, snapshot({ sequence: 2, acceleration_center_us: "998000" }), 1400, 20), true);
assert.strictEqual(state.history[(state.historyIndex + api.constants.HISTORY_CAPACITY - 1) % api.constants.HISTORY_CAPACITY].heldAcceleration, true);
assert.strictEqual(api.applySnapshot(state, snapshot({ boot_id: "1", sequence: 0 }), 1500, 20), true, "A new boot must reset the sequence domain.");
assert.strictEqual(state.historyLength, 1);
assert.strictEqual(api.sequenceNewer(0, 4294967295), true, "uint32 sequence rollover is new.");
assert.strictEqual(api.sequenceNewer(2147483648, 0), false, "Half-range must not be accepted.");

const bounded = api.createState(0);
for (let index = 0; index < 10000; index += 1) {
    assert.strictEqual(api.applySnapshot(bounded, snapshot({ sequence: index, acceleration_center_us: null, acceleration_mdeg_s2: null, valid: { angle: true, speed: true, acceleration: false } }), index, 1), true);
}
assert.strictEqual(bounded.historyLength, api.constants.HISTORY_CAPACITY);

function responseWith(parts, contentLength) {
    let index = 0;
    let cancelled = false;
    return {
        headers: { get: function (name) { return name === "content-length" ? contentLength : null; } },
        body: { getReader: function () { return { read: async function () { return index < parts.length ? { done: false, value: parts[index++] } : { done: true }; }, cancel: async function () { cancelled = true; }, releaseLock: function () {} }; } },
        cancelled: function () { return cancelled; },
    };
}

(async function () {
    const validBody = new TextEncoder().encode(JSON.stringify(snapshot()));
    const validResponse = responseWith([validBody.subarray(0, 40), validBody.subarray(40)], null);
    assert.strictEqual(await api.readJsonBody(validResponse), new TextDecoder().decode(validBody));
    const oversized = responseWith([new Uint8Array(api.constants.MAX_BODY_BYTES + 1)], null);
    await assert.rejects(api.readJsonBody(oversized), /Corps trop grand/);
    assert.strictEqual(oversized.cancelled(), true, "The oversized stream must be cancelled.");
    await assert.rejects(api.readJsonBody(responseWith([], String(api.constants.MAX_BODY_BYTES + 1))), /Corps trop grand/);
    console.log("web monitor component: 10025 checks, 0 failed");
}()).catch(function (error) { console.error(error); process.exitCode = 1; });
