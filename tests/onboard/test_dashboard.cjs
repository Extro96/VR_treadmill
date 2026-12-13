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
    let timer = 0;
    const stop = startPolling({
        fetch,
        setTimeout(callback, delay) {
            jobs.set(++timer, {callback, delay});
            return timer;
        },
        clearTimeout(id) { jobs.delete(id); },
    }, (sample, message) => observed.push({sample, message}));
    return {
        stop, observed, jobs,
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

test('HTTP and invalid JSON clear the display, with bounded retries and recovery', async () => {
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
    client.run(400);
    await settle();
    assert.deepEqual(last(client.observed), {sample: null, message: 'Réponse de mesure invalide'});
    client.run(800);
    await settle();
    assert.deepEqual(last(client.observed), {sample: healthy, message: undefined});
    assert.ok([...client.jobs.values()].some(job => job.delay === 200));
    client.stop();
    assert.equal(client.jobs.size, 0);
});

test('late response expires the view and a pending request is aborted before retry', async () => {
    let calls = 0;
    const client = harness(async (_, {signal}) => {
        if (++calls === 1) return {ok: true, json: async () => healthy};
        return new Promise((resolve, reject) => signal.addEventListener('abort', () => reject(signal.reason)));
    });
    await settle();
    client.run(200);
    assert.equal(calls, 2);
    assert.ok([...client.jobs.values()].every(job => job.delay === 1000));
    client.run(1000);
    assert.deepEqual(last(client.observed), {sample: null, message: 'Mesures expirées'});
    client.run(1000);
    await settle();
    assert.deepEqual(last(client.observed), {sample: null, message: 'Délai de réponse dépassé'});
    assert.equal(calls, 2);
    client.stop();
});

test('browser entry populates the view and clears measurements on resuming', async () => {
    const listeners = new Map();
    const elements = new Map(['state', 'angle', 'speed', 'acceleration', 'phase', 'diagnostic']
        .map(id => [id, {textContent: '—'}]));
    elements.set('chart', {getContext: () => null});
    let response = {ok: true, json: async () => healthy};
    const window = {
        fetch: async () => response,
        setTimeout() { return 1; },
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
