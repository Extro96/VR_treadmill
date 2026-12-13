"use strict";

const http = require("http");
const fs = require("fs");
const path = require("path");

const port = Number(process.env.PORT || 8081);
let sequence = 0;
let boot = 1;
const page = fs.readFileSync(path.resolve(__dirname, "../../firmware/main/web/index.html"));

function snapshot(mode) {
    if (mode === "reboot") {
        boot += 1;
        sequence = 0;
    } else if (mode !== "duplicate") {
        sequence = (sequence + 1) >>> 0;
    }
    const angle = (sequence * 173) % 4096;
    return {
        schema: 1, source: "SIMULATED", boot_id: String(boot), sequence: sequence,
        sample_us: String(sequence * 100000), published_us: String(sequence * 100000 + 1000),
        speed_center_us: String(sequence * 100000), acceleration_center_us: String(sequence * 100000),
        sample_age_us: 1000, sample_dt_us: 10000, i2c_duration_us: 0, diagnostic_age_us: 1000,
        raw: { angle: angle, status: 39, agc: 128, magnitude: 882 },
        angle_mdeg: Math.floor(angle * 360000 / 4096), speed_mdeg_s: 120000, acceleration_mdeg_s2: 0,
        valid: { angle: true, speed: true, acceleration: true }, magnet_ok: true, phase: "STEADY",
        phase_counts: { stopped: 0, steady: 1, accelerating: 0, decelerating: 0, reversing: 0, invalid: 0 },
        last_phase_us: "0",
        counters: { i2c_error: 0, diagnostic_error: 0, missed_deadline: 0, publish_drop: 0, http_reject: 0, json_overflow: 0, wifi_reconnect: 0 },
        wifi: { state: "READY", ipv4: "127.0.0.1" },
    };
}

http.createServer(function (request, response) {
    const requestUrl = new URL(request.url, "http://127.0.0.1");
    if (requestUrl.pathname === "/") {
        response.writeHead(200, { "content-type": "text/html; charset=utf-8", "cache-control": "no-store", "content-length": page.length });
        response.end(page);
        return;
    }
    if (requestUrl.pathname === "/api/snapshot") {
        const mode = requestUrl.searchParams.get("mode") || "current";
        if (mode === "malformed") {
            response.writeHead(200, { "content-type": "application/json; charset=utf-8" });
            response.end("{invalid");
            return;
        }
        if (mode === "slow") {
            setTimeout(function () { response.writeHead(200, { "content-type": "application/json; charset=utf-8" }); response.end(JSON.stringify(snapshot("current"))); }, 700);
            return;
        }
        const body = JSON.stringify(snapshot(mode));
        response.writeHead(200, { "content-type": "application/json; charset=utf-8", "cache-control": "no-store", "content-length": Buffer.byteLength(body) });
        response.end(body);
        return;
    }
    response.writeHead(404, { "content-type": "text/plain; charset=utf-8" });
    response.end("Fixture only. Open the embedded page from the ESP32 in target tests.");
}).listen(port, "127.0.0.1", function () { console.log("SIMULATED fixture: http://127.0.0.1:" + port + "/ (modes: duplicate, reboot, malformed, slow)"); });
