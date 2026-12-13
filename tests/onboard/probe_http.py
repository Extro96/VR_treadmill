"""Root-operated, bounded LAN qualification collector. Never opens COM or flashes.

Twenty API attempts start at least 200 ms apart, one request at a time, without
retry/catch-up. Then one silent and two identical partial-header sessions are
observed. Status, headers and raw body are persisted BEFORE JSON decoding.
Only run when root authorizes the measurement window and closes the dashboard.
"""

import argparse
import hashlib
import http.client
import ipaddress
import json
from pathlib import Path
import socket
import time

API_LIMIT = 2048
OPERATION_TIMEOUT = 3.0
ATTEMPTS = 20
PERIOD_SECONDS = .2


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + '\n', encoding='utf-8')


def error_details(error, stage):
    return {'stage': stage, 'type': type(error).__name__, 'errno': getattr(error, 'errno', None),
            'windows_error': getattr(error, 'winerror', None), 'message': str(error)}


def api_attempt(ip, output, index):
    record = {'index': index, 'status': None, 'headers': None, 'connect_ms': None,
              'response_ms': None, 'total_ms': None, 'body_file': f'api-{index:02}.body',
              'body_bytes': 0, 'body_complete': False, 'json_attempted': False, 'error': None}
    started = time.perf_counter_ns()
    record['pc_started_monotonic_ns'] = started
    connected = None
    finished = None
    connection = None
    response = None
    body = b''
    stage = 'connect'
    try:
        connection = socket.create_connection((ip, 80), timeout=OPERATION_TIMEOUT)
        connected = time.perf_counter_ns()
        record['connect_ms'] = (connected - started) / 1e6
        connection.settimeout(OPERATION_TIMEOUT)
        stage = 'send_request'
        connection.sendall(f'GET /api/onboard HTTP/1.1\r\nHost: {ip}\r\nConnection: close\r\n\r\n'.encode('ascii'))
        stage = 'read_headers'
        response = http.client.HTTPResponse(connection)
        response.begin()
        record['status'] = response.status
        record['headers'] = response.getheaders()  # A list preserves duplicate header evidence.
        write_json(output / f'api-{index:02}.headers.json', {'status': response.status, 'headers': record['headers']})
        stage = 'read_body'
        try:
            body = response.read(API_LIMIT + 1)
        except http.client.IncompleteRead as error:
            body = error.partial
            raise
        finished = time.perf_counter_ns()
        advertised = response.getheader('Content-Length')
        expected = int(advertised) if advertised is not None and advertised.isdecimal() else None
        record['body_complete'] = (len(body) == expected) if expected is not None else response.isclosed()
        if len(body) > API_LIMIT:
            raise ValueError('response exceeds the 2048-byte JSON contract; bounded prefix retained')
        if not record['body_complete']:
            raise ValueError('response body does not match advertised length; partial bytes retained')
    except (OSError, ValueError, http.client.HTTPException) as error:
        record['error'] = error_details(error, stage)
    finally:
        if finished is None:
            finished = time.perf_counter_ns()
        if response is not None:
            response.close()
        if connection is not None:
            connection.close()
        record['total_ms'] = (finished - started) / 1e6
        if connected is not None:
            record['response_ms'] = (finished - connected) / 1e6
        # This evidence is committed before any JSON parser can fail.
        (output / record['body_file']).write_bytes(body)
        record['body_bytes'] = len(body)
        record['body_sha256'] = hashlib.sha256(body).hexdigest()
        write_json(output / f'api-{index:02}.wire.json', record)
    if record['status'] == 200 and record['error'] is None:
        record['json_attempted'] = True
        try:
            record['snapshot'] = json.loads(body)
        except (UnicodeError, ValueError) as error:
            record['error'] = error_details(error, 'decode_json')
    write_json(output / f'api-{index:02}.result.json', record)
    return record


def session_probe(ip, output, index, kind):
    payload = b'' if kind == 'idle' else f'GET /api/onboard HTTP/1.1\r\nHost: {ip}\r\n'.encode('ascii')
    record = {'index': index, 'kind': kind, 'sent_hex': payload.hex(), 'connect_ms': None,
              'from_connect_done_ms': None, 'total_ms': None, 'eof': False, 'error': None}
    connection = None
    started = time.perf_counter_ns()
    record['pc_started_monotonic_ns'] = started
    connected = None
    received = bytearray()
    try:
        connection = socket.create_connection((ip, 80), timeout=OPERATION_TIMEOUT)
        connected = time.perf_counter_ns()
        record['connect_ms'] = (connected - started) / 1e6
        if payload:
            connection.sendall(payload)
        deadline = time.perf_counter() + OPERATION_TIMEOUT
        while len(received) <= 8192:
            remaining = deadline - time.perf_counter()
            if remaining <= 0:
                raise TimeoutError('bounded session observation elapsed without EOF')
            connection.settimeout(remaining)
            chunk = connection.recv(min(1024, 8193 - len(received)))
            if not chunk:
                record['eof'] = True
                break
            received.extend(chunk)
        if len(received) > 8192:
            raise ValueError('session response exceeds bounded observation size')
    except (OSError, ValueError) as error:
        record['error'] = error_details(error, 'observe_session')
    finally:
        finished = time.perf_counter_ns()
        if connection is not None:
            connection.close()
        record['total_ms'] = (finished - started) / 1e6
        if connected is not None:
            record['from_connect_done_ms'] = (finished - connected) / 1e6
        name = f'session-{index:02}.received'
        (output / name).write_bytes(received)
        record['received_file'] = name
        record['received_bytes'] = len(received)
        write_json(output / f'session-{index:02}.json', record)
    return record


def collect(ip, output):
    ip = str(ipaddress.IPv4Address(ip))  # Explicit literal only; no DNS or credential-bearing URL.
    output.mkdir(parents=True, exist_ok=False)
    write_json(output / 'collection.json', {'ip': ip, 'api_attempts': ATTEMPTS, 'minimum_start_spacing_ms': 200,
                                          'clock': 'PC monotonic QueryPerformanceCounter; not ESP admission/close clock',
                                          'clock_implementation': time.get_clock_info('perf_counter').implementation,
                                          'clock_resolution_seconds': time.get_clock_info('perf_counter').resolution,
                                          'operation_timeout_s': OPERATION_TIMEOUT, 'automatic_retries': False})
    attempts = []
    for index in range(ATTEMPTS):
        started = time.perf_counter()
        attempts.append(api_attempt(ip, output, index))
        write_json(output / 'api-polling.json', attempts)
        if index + 1 < ATTEMPTS:
            time.sleep(max(0, PERIOD_SECONDS - (time.perf_counter() - started)))
    probes = []
    for index, kind in enumerate(('idle', 'partial', 'partial')):
        probes.append(session_probe(ip, output, index, kind))
        write_json(output / 'session-probes.json', probes)
    summary = {'API_attempts': len(attempts), 'decoded_JSON_200': sum(item['status'] == 200 and item['error'] is None for item in attempts),
               'API_error_indices': [item['index'] for item in attempts if item['error'] is not None or item['status'] != 200],
               'remote_EOF_observations': [{'kind': item['kind'], 'eof': item['eof'],
                                            'after_connect_ms': item['from_connect_done_ms'], 'error': item['error']} for item in probes],
               'note': 'No 250ms server qualification is inferred from this PC clock alone; compare independent SDF close ages.'}
    write_json(output / 'summary.json', summary)
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ip', required=True)
    parser.add_argument('--output', type=Path, required=True, help='fresh directory; existing evidence is never overwritten')
    arguments = parser.parse_args()
    print(json.dumps(collect(arguments.ip, arguments.output), indent=2))
