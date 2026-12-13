/* SPDX-License-Identifier: MIT */
'use strict';
const assert = require('assert').strict;
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const html = fs.readFileSync(path.join(__dirname, '../../main/web/index.html'), 'utf8');
const script = html.match(/<script>([\s\S]*?)<\/script>/)[1];
const context = {module: {exports: {}}, AbortController};
new vm.Script(script).runInNewContext(context);
const {validate, createPoller, PHASES} = context.module.exports;
function fixture() {
    return {schema: 1, source: 'REAL', now_us: '1000000', sample_us: '999000',
        speed_center_us: '995000', acceleration_center_us: '990000', age_us: 1000,
        raw: 1925, status: 32, angle_mdeg: 169189, speed_mdeg_s: -123456,
        acceleration_mdeg_s2: 456789, phase: 3,
        valid: {raw: true, angle: true, speed: true, acceleration: true, status: true},
        errors: {native: 0, admission: 0}, counts: {cycles: 1, native_errors: 0,
            slow_reads: 0, magnet_errors: 0, timing_errors: 0, core_errors: 0,
            publish_drops: 0, skipped: 0, phase_entries: [1, 0, 0, 0, 0, 0, 0]},
        timing: {bus_us: 710, core_us: 20, cycle_us: 730},
        resources: {heap_free_bytes: 200000, heap_minimum_bytes: 190000,
            heap_largest_bytes: 100000, http_stack_free_bytes: 3000}};
}
function invalidFixture() {
    const data = fixture();
    Object.keys(data.valid).forEach(key => { data.valid[key] = false; });
    ['raw', 'status', 'angle_mdeg', 'speed_mdeg_s', 'acceleration_mdeg_s2',
        'speed_center_us', 'acceleration_center_us'].forEach(key => { data[key] = null; });
    data.phase = 6;
    return data;
}
function rejects(change) {
    const data = fixture(); change(data); assert.throws(() => validate(data));
}
function harness() {
    let clock = 0;
    let next = 0;
    const timers = new Map();
    const requests = [];
    const received = [];
    const cleared = [];
    const env = {
        now: () => clock,
        setTimeout(fn, delay) { const id = ++next; timers.set(id, {fn, at: clock + delay}); return id; },
        clearTimeout(id) { timers.delete(id); },
        setInterval(fn, delay) { assert.equal(delay, 200); return 'interval'; },
        clearInterval() {},
        fetch(url, options) {
            assert.equal(url, '/api/onboard'); assert.equal(options.cache, 'no-store');
            return new Promise((resolve, reject) => requests.push({resolve, reject, options}));
        }
    };
    const poller = createPoller(env, data => received.push(data), message => cleared.push(message));
    return {poller, requests, received, cleared,
        async respond(data = fixture(), ok = true) {
            requests[requests.length - 1].resolve({ok, status: ok ? 200 : 503, json: async () => data});
            await flush();
        },
        advance(ms) {
            clock += ms;
            for (const [id, timer] of [...timers]) {
                if (timer.at <= clock) { timers.delete(id); timer.fn(); }
            }
        }};
}
async function flush() { for (let index = 0; index < 8; ++index) await Promise.resolve(); }
async function checkRendering() {
    const nodes = new Map();
    const timers = new Map();
    const drawing = {clearRect() {}, beginPath() {}, lineTo() {}, moveTo() {}, fillRect() {}, stroke() {}};
    let interval;
    let timerId = 0;
    let clock = 0;
    let data = fixture();
    const window = {
        devicePixelRatio: 1,
        fetch: async () => ({ok: true, json: async () => data}),
        setTimeout(fn) { const id = ++timerId; timers.set(id, fn); return id; },
        clearTimeout(id) { timers.delete(id); },
        setInterval(fn) { interval = fn; return 1; }, clearInterval() {}, addEventListener() {}
    };
    const document = {getElementById(id) {
        if (!nodes.has(id)) nodes.set(id, {textContent: '', value: 'speed', clientWidth: 400,
            getContext: () => drawing, addEventListener() {}});
        return nodes.get(id);
    }};
    new vm.Script(script).runInNewContext({window, document, AbortController, performance: {now: () => clock}});
    await flush();
    assert.ok(nodes.get('speed').textContent.includes('123'));
    assert.equal(nodes.get('source').textContent, 'REAL');
    assert.ok(nodes.get('magnet').textContent.includes('MD 1 · ML 0 · MH 0'));
    data = invalidFixture(); await interval();
    assert.equal(nodes.get('speed').textContent, '—');
    assert.ok(nodes.get('connection').textContent.includes('Connecté'));
    data = fixture(); await interval();
    clock = 1000;
    for (const fn of [...timers.values()]) fn();
    assert.equal(nodes.get('angle').textContent, '—');
    assert.ok(nodes.get('connection').textContent.includes('expiré'));
    data = fixture(); await interval();
    data = {}; await interval();
    for (const id of ['angle', 'speed', 'acceleration', 'phase', 'source', 'magnet', 'age', 'timestamp', 'validity', 'details']) {
        assert.equal(nodes.get(id).textContent, '—', id);
    }
}
async function run() {
    assert.equal(validate(fixture()).speed_mdeg_s, -123456);
    assert.equal(validate(invalidFixture()).phase, 6);
    assert.equal(PHASES.length, 7);
    for (let phase = 0; phase <= 6; ++phase) {
        const data = fixture(); data.phase = phase; assert.equal(validate(data).phase, phase);
    }
    const wide = invalidFixture();
    wide.now_us = '18446744073709551615'; wide.sample_us = '1'; wide.age_us = 4294967295;
    assert.equal(validate(wide).now_us, wide.now_us);
    const precise = fixture();
    precise.now_us = '9007199254740993'; precise.sample_us = '9007199254739993';
    precise.speed_center_us = '9007199254735993'; precise.acceleration_center_us = '9007199254730993';
    assert.equal(validate(precise).age_us, 1000);
    const stale = invalidFixture(); stale.age_us = 21000; stale.sample_us = '979000';
    assert.equal(validate(stale).age_us, 21000);
    const empty = invalidFixture(); empty.sample_us = null; empty.age_us = null;
    empty.timing = {bus_us: null, core_us: null, cycle_us: null}; validate(empty);
    for (const key of ['bus_us', 'core_us', 'cycle_us']) {
        const unmeasured = JSON.parse(JSON.stringify(empty));
        unmeasured.timing[key] = 0;
        assert.throws(() => validate(unmeasured), 'reject unmeasured ' + key);
    }
    const nativeFailure = invalidFixture(); nativeFailure.errors.native = 263;
    validate(nativeFailure);
    const magneticFault = invalidFixture(); magneticFault.status = 16;
    magneticFault.valid.status = true;
    magneticFault.errors.admission = -6;
    validate(magneticFault);
    const mutations = [d => { delete d.schema; }, d => { d.source = 'SIM'; },
        d => { d.now_us = 1000000; }, d => { d.now_us = '18446744073709551616'; },
        d => { d.now_us = '-1'; }, d => { d.valid.raw = 1; }, d => { d.raw = null; },
        d => { d.valid.raw = false; }, d => { d.raw = 4096; }, d => { d.angle_mdeg = 360000; },
        d => { d.speed_mdeg_s = Infinity; }, d => { d.acceleration_mdeg_s2 = 2147483648; },
        d => { d.phase = 7; }, d => { d.status = -1; }, d => { d.counts.phase_entries.pop(); },
        d => { d.counts.skipped = -1; }, d => { d.errors.native = 0.5; },
        d => { d.errors.native = 263; },
        d => { delete d.timing.bus_us; }, d => { d.resources.heap_free_bytes = null; },
        d => { d.sample_us = '1000001'; }, d => { d.speed_center_us = '999001'; },
        d => { d.acceleration_center_us = null; }, d => { d.acceleration_center_us = '1'; },
        d => { d.age_us = 999; }, d => { d.sample_us = '979999'; d.age_us = 20001; }];
    mutations.forEach(rejects);
    const pending = harness();
    await pending.poller.poll(); assert.equal(pending.requests.length, 1);
    pending.advance(1000); assert.equal(pending.requests[0].options.signal.aborted, true);
    assert.equal(pending.cleared.length, 1);
    await pending.respond(); assert.equal(pending.received.length, 0);
    const normal = harness(); await normal.respond(); assert.equal(normal.received.length, 1);
    const inFlight = normal.poller.poll(); normal.advance(1000);
    assert.ok(normal.cleared.length > 0, 'old snapshot expires while a request is pending');
    await normal.respond(); await inFlight;
    const malformed = harness(); await malformed.respond({schema: 1});
    assert.equal(malformed.received.length, 0); assert.equal(malformed.cleared.length, 1);
    const http = harness(); await http.respond(null, false); assert.equal(http.cleared.length, 1);
    const network = harness(); network.requests[0].reject(Error('offline')); await flush();
    assert.equal(network.cleared.length, 1);
    const body = harness(); body.requests[0].resolve({ok: true, json: () => new Promise(() => {})});
    await flush(); body.advance(1000); assert.equal(body.cleared.length, 1);
    const history = harness(); await history.respond();
    for (let index = 0; index < 305; ++index) {
        const promise = history.poller.poll(); await history.respond(); await promise;
    }
    assert.equal(history.poller.history.length, 300);
    const restart = fixture(); restart.now_us = '500000'; restart.sample_us = '499000';
    restart.speed_center_us = '495000'; restart.acceleration_center_us = '490000';
    const promise = history.poller.poll(); await history.respond(restart); await promise;
    assert.equal(history.poller.history.length, 1);
    const stopped = harness(); stopped.poller.stop(); await stopped.respond();
    assert.equal(stopped.received.length, 0);
    assert.ok(!/<(?:script|link)[^>]+(?:src|href)=["']https?:/i.test(html));
    await checkRendering();
    console.log('PASS: schema, ranges, nulls, phases, uint64, stale, abort/body timeout, expiry, one pending, errors, history/reset/stop');
}
run().catch(error => { console.error(error); process.exitCode = 1; });
