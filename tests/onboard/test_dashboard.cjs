const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const web = path.resolve(__dirname, '../../testbench/as5600_onboard/main/web');
const {startPolling} = require(path.join(web, 'dashboard.js'));
const cases = [];
const test = (name, check) => cases.push({name, check});
const last = items => items[items.length - 1];

function harness(fetch) {
    const observed = [];
    const jobs = new Map();
    const clock = {now: 0};
    let timer = 0;
    const stop = startPolling({
        fetch,
        performance: {now: () => clock.now},
        setTimeout(callback, delay) {
            jobs.set(++timer, {callback, delay});
            return timer;
        },
        clearTimeout(id) { jobs.delete(id); },
    }, (sample, message, heldMs) => observed.push(heldMs === undefined ? {sample, message} : {sample, message, heldMs}));
    return {
        stop, observed, jobs, clock,
        delays: () => [...jobs.values()].map(job => job.delay).sort((a, b) => a - b),
        run(delay) {
            const entry = [...jobs].find(([, job]) => job.delay === delay);
            assert.ok(entry, 'No timer for ' + delay + ' ms');
            jobs.delete(entry[0]);
            entry[1].callback();
        },
    };
}

const settle = () => new Promise(resolve => setImmediate(resolve));

const healthy = {
    schema: 1, source: 'REAL', now_us: '1000020', sample_us: '1000000',
    speed_center_us: null, acceleration_center_us: null, age_us: 20,
    raw: 100, angle_mdeg: 8790, speed_mdeg_s: null, acceleration_mdeg_s2: null, status: 32, phase: 0,
    valid: {raw: true, angle: true, speed: false, acceleration: false, status: true},
    errors: {native: 0, admission: 0},
    counts: {cycles: 1, native_errors: 0, slow_reads: 0, magnet_errors: 0, timing_errors: 0,
        core_errors: 0, publish_drops: 0, skipped: 0, phase_entries: [1, 0, 0, 0, 0, 0, 0]},
    timing: {bus_us: 730, core_us: 18, cycle_us: 750},
    resources: {heap_free_bytes: 200000, heap_minimum_bytes: 198000, heap_largest_bytes: 110592,
        http_stack_free_bytes: 2400},
};

test('page stays informative without its deferred script', () => {
    const page = fs.readFileSync(path.join(web, 'index.html'), 'utf8');
    assert.match(page, /<script src="\/dashboard\.js" defer><\/script>/);
    assert.match(page, /role="status">Mesures indisponibles/);
});

test('HTTP and invalid JSON without a prior sample clear the display, retry at the period, then recover', async () => {
    const replies = [
        {ok: false, status: 503},
        {ok: true, json: async () => { throw new SyntaxError('incomplete JSON'); }},
        {ok: true, json: async () => healthy},
    ];
    const client = harness(async (url, options) => {
        assert.equal(url, '/api/onboard');
        assert.equal(options.cache, 'no-store');
        return replies.shift();
    });
    await settle();
    assert.deepEqual(last(client.observed), {sample: null, message: 'API indisponible (HTTP 503)'});
    client.run(200);
    await settle();
    assert.deepEqual(last(client.observed), {sample: null, message: 'Réponse de mesure invalide'});
    client.run(200);
    await settle();
    assert.deepEqual(last(client.observed), {sample: healthy, message: undefined});
    assert.ok([...client.jobs.values()].some(job => job.delay === 200));
    client.stop();
    assert.equal(client.jobs.size, 0);
});

const hanging = (_, {signal}) => new Promise((resolve, reject) => signal.addEventListener('abort', () => reject(signal.reason)));

test('one timed-out poll holds the last sample with its age, without a gap or backoff', async () => {
    let calls = 0;
    const client = harness(async (url, options) => (++calls === 1 ? {ok: true, json: async () => healthy} : hanging(url, options)));
    await settle();
    client.run(200);
    assert.deepEqual(client.delays(), [500, 1000]);
    client.clock.now = 700;
    client.run(500);
    await settle();
    assert.deepEqual(last(client.observed), {sample: healthy, message: 'Délai de réponse dépassé', heldMs: 700});
    assert.ok(client.observed.every(entry => entry.sample !== null));
    assert.deepEqual(client.delays(), [200, 1000]);
    client.stop();
    assert.equal(client.jobs.size, 0);
});

test('a held sample still expires one second after it was received while a request is pending', async () => {
    let calls = 0;
    const client = harness(async (url, options) => (++calls === 1 ? {ok: true, json: async () => healthy} : hanging(url, options)));
    await settle();
    client.run(200);
    client.run(1000);
    assert.deepEqual(last(client.observed), {sample: null, message: 'Mesures expirées'});
    client.run(500);
    await settle();
    assert.deepEqual(last(client.observed), {sample: null, message: 'Délai de réponse dépassé'});
    assert.equal(calls, 2);
    client.stop();
});

test('only the third consecutive failure shows a gap, then retries back off to two seconds', async () => {
    let calls = 0;
    const client = harness(async () => (++calls === 1 ? {ok: true, json: async () => healthy} : {ok: false, status: 503}));
    await settle();
    const message = 'API indisponible (HTTP 503)';
    for (const age of [50, 100]) {
        client.clock.now = age;
        client.run(200);
        await settle();
        assert.deepEqual(last(client.observed), {sample: healthy, message, heldMs: age});
    }
    client.run(200);
    await settle();
    assert.deepEqual(last(client.observed), {sample: null, message});
    assert.deepEqual(client.delays(), [400]);
    for (const delay of [400, 800, 1600, 2000]) {
        client.run(delay);
        await settle();
    }
    assert.deepEqual(client.delays(), [2000]);
    assert.equal(calls, 8);
    client.stop();
});

test('a valid poll after a transient failure resets the failure count', async () => {
    const replies = [true, false, true, false];
    const client = harness(async () => (replies.shift() ? {ok: true, json: async () => healthy} : {ok: false, status: 503}));
    for (let index = 0; index < 4; ++index) {
        if (index > 0) client.run(200);
        await settle();
    }
    assert.deepEqual(client.observed.map(entry => entry.heldMs !== undefined), [false, true, false, true]);
    assert.ok(client.observed.every(entry => entry.sample === healthy));
    client.stop();
});

test('browser entry populates the view and clears measurements on resuming', async () => {
    const listeners = new Map();
    const elements = new Map(['state', 'angle', 'speed', 'acceleration', 'phase', 'diagnostic']
        .map(id => [id, {textContent: '—'}]));
    elements.set('chart', {getContext: () => null});
    let response = {ok: true, json: async () => healthy};
    const polls = [];
    const window = {
        fetch: async () => response,
        setTimeout(callback, delay) { if (delay === 200) polls.push(callback); return 1; },
        clearTimeout() {},
        addEventListener(name, callback) { listeners.set(name, callback); },
    };
    vm.runInNewContext(fs.readFileSync(path.join(web, 'dashboard.js'), 'utf8'), {
        window, AbortController, document: {getElementById: id => elements.get(id)},
    });
    listeners.get('pageshow')();
    await settle();
    assert.equal(elements.get('state').textContent, 'Connecté');
    assert.equal(elements.get('angle').textContent, '8,79 °');
    response = {ok: false, status: 503};
    polls.pop()();
    await settle();
    assert.match(elements.get('state').textContent, /^Dernière mesure il y a \d+ ms · API indisponible \(HTTP 503\)$/);
    assert.equal(elements.get('angle').textContent, '8,79 °');
    listeners.get('pagehide')();
    response = {ok: false, status: 503};
    listeners.get('pageshow')();
    assert.equal(elements.get('angle').textContent, '—');
    await settle();
    assert.match(elements.get('state').textContent, /HTTP 503/);
    listeners.get('pagehide')();
});

(async () => {
    for (const {name, check} of cases) {
        await check();
        process.stdout.write('PASS ' + name + '\n');
    }
})().catch(error => {
    console.error(error);
    process.exitCode = 1;
});
