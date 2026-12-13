"use strict";

const assert = require("assert");
const fs = require("fs");
const path = require("path");
const vm = require("vm");

const root = path.resolve(__dirname, "../..");
const html = fs.readFileSync(path.join(root, "firmware/main/web/index.html"), "utf8");
const script = html.match(/<script>\s*([\s\S]*?)<\/script>/i);

assert.ok(script, "The embedded diagnostic page must contain one client script.");

const window = {
    AbortController: AbortController,
    TextDecoder: TextDecoder,
    TextEncoder: TextEncoder,
    performance: { now: function () { return 1000; } },
    setTimeout: function () { return 1; },
    clearTimeout: function () {},
    requestAnimationFrame: function () { return 1; },
    cancelAnimationFrame: function () {},
};
window.window = window;
vm.runInNewContext(script[1], {
    Array: Array,
    BigInt: BigInt,
    Error: Error,
    JSON: JSON,
    Math: Math,
    Number: Number,
    Object: Object,
    RegExp: RegExp,
    Set: Set,
    String: String,
    Uint8Array: Uint8Array,
    window: window,
});

const api = window.benchMonitor;

function create_snapshot(overrides)
{
    const snapshot = {
        schema: 1,
        source: "REAL",
        boot_id: "42",
        sequence: 0,
        sample_us: "1000",
        published_us: "1001",
        speed_center_us: "1000",
        acceleration_center_us: "1000",
        sample_age_us: 1,
        sample_dt_us: 10,
        i2c_duration_us: 1,
        diagnostic_age_us: 1,
        raw: { angle: 0, status: 0, agc: 0, magnitude: 0 },
        angle_mdeg: 0,
        speed_mdeg_s: 0,
        acceleration_mdeg_s2: 0,
        valid: { angle: true, speed: true, acceleration: true },
        magnet_ok: true,
        phase: "STEADY",
        phase_counts: { stopped: 0, steady: 0, accelerating: 0, decelerating: 0, reversing: 0, invalid: 0 },
        last_phase_us: "0",
        counters: { i2c_error: 0, diagnostic_error: 0, missed_deadline: 0, publish_drop: 0, http_reject: 0, json_overflow: 0, wifi_reconnect: 0 },
        wifi: { state: "READY", ipv4: "" },
    };

    return Object.assign(snapshot, overrides || {});
}

assert.strictEqual(api.validateSnapshot(create_snapshot()).source, "REAL");
assert.strictEqual(api.validateSnapshot(create_snapshot({ source: "SIMULATED" })).source, "SIMULATED");
assert.strictEqual(api.validateSnapshot(create_snapshot({ sample_us: "0", published_us: "0", speed_center_us: null, acceleration_center_us: null, sample_age_us: null, sample_dt_us: null, i2c_duration_us: null, diagnostic_age_us: null, raw: { angle: null, status: null, agc: null, magnitude: null }, angle_mdeg: null, speed_mdeg_s: null, acceleration_mdeg_s2: null, valid: { angle: false, speed: false, acceleration: false }, magnet_ok: null, phase: "WARMUP" })).sample_us, "0");
assert.throws(function () { api.validateSnapshot(create_snapshot({ published_us: "999" })); }, /antérieur/);
assert.throws(function () { api.validateSnapshot(create_snapshot({ speed_center_us: "1002" })); }, /postérieur/);
assert.throws(function () { api.validateSnapshot(create_snapshot({ acceleration_center_us: "1002" })); }, /postérieur/);

const state = api.createState(0);
assert.strictEqual(api.applySnapshot(state, create_snapshot(), 100, 20), true);
assert.strictEqual(api.applySnapshot(state, create_snapshot(), 200, 20), false);
assert.strictEqual(state.lastReceived, 100);
assert.strictEqual(api.snapshotAge(state, 700), 620.001);
assert.strictEqual(api.applySnapshot(state, create_snapshot({ sequence: 1, valid: { angle: false, speed: false, acceleration: false }, angle_mdeg: null, speed_mdeg_s: null, acceleration_mdeg_s2: null, speed_center_us: null, acceleration_center_us: null, magnet_ok: null }), 800, 10), true);
assert.strictEqual(state.history[(state.historyIndex + api.constants.HISTORY_CAPACITY - 1) % api.constants.HISTORY_CAPACITY].speed, null);

console.log("web independent contract: 10 checks, 0 failed");
