/* SPDX-License-Identifier: MIT */
(() => {
    'use strict';
    const U32 = 4294967295;
    const PHASES = ['Initialisation', 'À l’arrêt', 'Vitesse stable', 'Accélération', 'Décélération', 'Inversion', 'Invalide'];
    const FLAGS = ['raw', 'angle', 'speed', 'acceleration', 'status'];
    const COUNTS = ['cycles', 'native_errors', 'slow_reads', 'magnet_errors', 'timing_errors', 'core_errors', 'publish_drops', 'skipped'];
    const RESOURCES = ['heap_free_bytes', 'heap_minimum_bytes', 'heap_largest_bytes', 'http_stack_free_bytes'];
    const object = value => value !== null && typeof value === 'object' && !Array.isArray(value);
    const integer = (value, min, max) => Number.isInteger(value) && value >= min && value <= max;
    function timestamp(value, nullable = true) {
        if (value === null && nullable) return null;
        if (typeof value !== 'string' || !/^(0|[1-9][0-9]{0,19})$/.test(value)) throw Error('timestamp');
        const time = BigInt(value);
        if (time > 18446744073709551615n) throw Error('uint64');
        return time;
    }
    function validate(data) {
        if (!object(data) || data.schema !== 1 || data.source !== 'REAL') throw Error('schema/source');
        const now = timestamp(data.now_us, false);
        const sample = timestamp(data.sample_us);
        const speed = timestamp(data.speed_center_us);
        const acceleration = timestamp(data.acceleration_center_us);
        if (!object(data.valid) || FLAGS.some(key => typeof data.valid[key] !== 'boolean')) throw Error('valid');
        const fields = [['raw', 'raw', 0, 4095], ['angle', 'angle_mdeg', 0, 359999],
            ['speed', 'speed_mdeg_s', -2147483648, 2147483647],
            ['acceleration', 'acceleration_mdeg_s2', -2147483648, 2147483647], ['status', 'status', 0, 255]];
        for (const [flag, key, min, max] of fields) {
            if (data.valid[flag] ? !integer(data[key], min, max) : data[key] !== null) throw Error(key);
        }
        if (!integer(data.phase, 0, 6)) throw Error('phase');
        if ((speed !== null) !== data.valid.speed || (acceleration !== null) !== data.valid.acceleration) throw Error('centers');
        if ((sample === null) !== (data.age_us === null)) throw Error('age');
        if (sample !== null) {
            if (sample > now || !integer(data.age_us, 0, U32)) throw Error('sample order');
            const age = now - sample;
            if (BigInt(data.age_us) !== (age > BigInt(U32) ? BigInt(U32) : age)) throw Error('age mismatch');
        }
        if (FLAGS.some(key => data.valid[key]) && (sample === null || data.age_us > 20000)) throw Error('stale');
        if (speed !== null && (sample === null || speed > sample)) throw Error('speed order');
        if (acceleration !== null && (sample === null || acceleration > sample || now - acceleration > 250000n)) throw Error('acceleration order');
        if (!object(data.errors) || !integer(data.errors.native, -2147483648, 2147483647) || !integer(data.errors.admission, -2147483648, 2147483647)) throw Error('errors');
        if (data.errors.native !== 0 && FLAGS.some(key => data.valid[key])) throw Error('native error validity');
        if (!object(data.counts) || COUNTS.some(key => !integer(data.counts[key], 0, U32)) ||
            !Array.isArray(data.counts.phase_entries) || data.counts.phase_entries.length !== 7 ||
            data.counts.phase_entries.some(value => !integer(value, 0, U32))) throw Error('counts');
        if (!object(data.timing) || ['bus_us', 'core_us', 'cycle_us'].some(key =>
            data.timing[key] !== null && !integer(data.timing[key], 0, U32))) throw Error('timing');
        if (sample === null && ['bus_us', 'core_us', 'cycle_us'].some(key => data.timing[key] !== null)) throw Error('unmeasured timing');
        if (!object(data.resources) || RESOURCES.some(key => !integer(data.resources[key], 0, U32))) throw Error('resources');
        return data;
    }

    const PERIOD_MS = 200;
    const TIMEOUT_MS = 500;
    const STALE_MS = 1000;
    const FAST = 2;
    const MAX_RETRY_MS = 2000;
    const WINDOW = 60;

    function startPolling(env, show) {
        const controller = new AbortController();
        const clock = () => (env.performance || Date).now();
        let timer, freshness, last = null, failures = 0;

        async function poll() {
            const request = new AbortController();
            const abort = () => request.abort();
            const timeout = env.setTimeout(abort, TIMEOUT_MS);
            controller.signal.addEventListener('abort', abort, {once: true});
            let sample = null;
            let message;
            try {
                const response = await env.fetch('/api/onboard', {cache: 'no-store', signal: request.signal});
                if (!response.ok) {
                    message = 'API indisponible (HTTP ' + response.status + ')';
                } else {
                    try {
                        sample = validate(await response.json());
                    } catch (error) {
                        if (error.name === 'TypeError' || request.signal.aborted) throw error;
                        message = 'Réponse de mesure invalide';
                    }
                }
            } catch (_) {
                message = request.signal.aborted ? 'Délai de réponse dépassé' : 'Connexion au banc interrompue';
            } finally {
                env.clearTimeout(timeout);
                controller.signal.removeEventListener('abort', abort);
            }

            if (controller.signal.aborted) return;
            if (request.signal.aborted) {
                sample = null;
                message = 'Délai de réponse dépassé';
            }
            if (sample !== null) {
                failures = 0;
                last = {sample, at: clock()};
                env.clearTimeout(freshness);
                show(sample, message);
                freshness = env.setTimeout(() => { last = null; show(null, 'Mesures expirées'); }, STALE_MS);
            } else if (++failures <= FAST && last !== null) {
                show(last.sample, message, clock() - last.at | 0);
            } else {
                last = null; env.clearTimeout(freshness); show(null, message);
            }
            timer = env.setTimeout(poll, Math.min(PERIOD_MS * 2 ** Math.max(failures - FAST, 0), MAX_RETRY_MS));
        }

        poll();
        return () => {
            controller.abort();
            env.clearTimeout(timer);
            env.clearTimeout(freshness);
        };
    }

    if (typeof module !== 'undefined' && module.exports) {
        module.exports = {validate, startPolling};
        return;
    }

    const get = id => document.getElementById(id);
    const write = (id, value) => { if (get(id).textContent !== value) get(id).textContent = value; };
    const number = new Intl.NumberFormat('fr', {maximumFractionDigits: 3});
    const format = (value, unit) => value === null ? '—' : number.format(value / 1000) + ' ' + unit;
    const points = [];
    let lastTime = null;

    function plot() {
        const canvas = get('chart');
        const context = canvas.getContext('2d');
        if (context === null) return;
        const middle = canvas.height / 2;
        const extent = Math.max(1000, ...points.filter(value => value !== null).map(Math.abs));
        context.clearRect(0, 0, canvas.width, canvas.height);
        context.fillStyle = '#50636a';
        context.fillRect(0, middle, canvas.width, 1);
        context.beginPath();
        context.strokeStyle = '#8de5c8';
        context.lineWidth = 2;
        let previousValid = false;
        points.forEach((value, index) => {
            if (value !== null) {
                const x = (WINDOW - points.length + index) * (canvas.width - 1) / (WINDOW - 1);
                const y = middle - value * (middle - 4) / extent;
                if (previousValid) context.lineTo(x, y);
                else {
                    context.moveTo(x, y);
                    context.lineTo(x + 1, y);
                }
            }
            previousValid = value !== null;
        });
        context.stroke();
    }

    function show(sample, message, heldMs) {
        const held = heldMs !== undefined;
        if (sample !== null && !held) {
            const time = BigInt(sample.now_us);
            if (lastTime !== null && time < lastTime) points.length = 0;
            lastTime = time;
        }
        const speed = sample?.speed_mdeg_s ?? null;
        if (!held && (speed !== null || points[points.length - 1] !== null)) points.push(speed);
        if (points.length > WINDOW) points.shift();

        write('state', held ? 'Dernière mesure il y a ' + heldMs + ' ms · ' + message : sample === null ? message
            : sample.valid.angle ? 'Connecté' : 'Connecté · mesure capteur invalide');
        write('angle', format(sample?.angle_mdeg ?? null, '°'));
        write('speed', format(speed, '°/s'));
        write('acceleration', format(sample?.acceleration_mdeg_s2 ?? null, '°/s²'));
        write('phase', sample === null ? '—' : PHASES[sample.phase]);
        write('diagnostic', sample === null ? '—' : [
            'RAW ' + (sample.raw ?? '—') + ' · STATUS ' + (sample.status ?? '—'),
            'Âge ' + format(sample.age_us, 'ms') + ' · Lecture ' + (sample.timing.bus_us ?? '—') + ' µs',
            'Cycles ' + sample.counts.cycles + ' · Créneaux sautés ' + sample.counts.skipped,
            'Erreurs I²C ' + sample.counts.native_errors + ' · Lectures lentes ' + sample.counts.slow_reads,
            'Erreurs magnétiques ' + sample.counts.magnet_errors + ' · Publications perdues ' + sample.counts.publish_drops,
            'Erreurs de cadence ' + sample.counts.timing_errors + ' · Erreurs de calcul ' + sample.counts.core_errors,
        ].join('\n'));
        plot();
    }

    let stop = null;
    window.addEventListener('pageshow', () => {
        if (stop !== null) return;
        show(null, 'Connexion au banc…');
        stop = startPolling(window, show);
    });
    window.addEventListener('pagehide', () => {
        if (stop !== null) stop();
        stop = null;
    });
})();
