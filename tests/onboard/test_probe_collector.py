"""Critical collector evidence-retention checks, with no network calls."""

import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import probe_http as probe


class Socket:
    def __init__(self, response):
        self.response = response
        self.sent = []

    def settimeout(self, value):
        pass

    def sendall(self, value):
        self.sent.append(value)

    def makefile(self, mode):
        return io.BytesIO(self.response)

    def close(self):
        pass


class Collector(unittest.TestCase):
    def test_bad_json_keeps_status_headers_and_body_before_decode(self):
        response = b'HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 1\r\n\r\n{'
        connection = Socket(response)
        real_loads = json.loads
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)

            def decode(raw):
                self.assertEqual((output / 'api-00.body').read_bytes(), b'{')
                saved = real_loads((output / 'api-00.wire.json').read_text())
                self.assertEqual(saved['status'], 200)
                self.assertIsNotNone(saved['headers'])
                return real_loads(raw)

            with patch.object(probe.socket, 'create_connection', return_value=connection), patch.object(probe.json, 'loads', side_effect=decode):
                result = probe.api_attempt('192.0.2.1', output, 0)
            self.assertEqual(result['status'], 200)
            self.assertEqual(result['error']['stage'], 'decode_json')
            self.assertEqual(result['error']['type'], 'JSONDecodeError')
            self.assertEqual(result['body_bytes'], 1)
            self.assertEqual(len(connection.sent), 1)

    def test_empty_503_is_preserved_as_http_response_without_json_retry(self):
        connection = Socket(b'HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\n\r\n')
        with tempfile.TemporaryDirectory() as directory, patch.object(probe.socket, 'create_connection', return_value=connection), patch.object(probe.json, 'loads', side_effect=AssertionError('must not decode a 503 as a successful snapshot')):
            result = probe.api_attempt('192.0.2.1', Path(directory), 2)
        self.assertEqual(result['status'], 503)
        self.assertFalse(result['json_attempted'])
        self.assertIsNone(result['error'])
        self.assertEqual(len(connection.sent), 1)

    def test_existing_output_fails_before_network_open(self):
        with tempfile.TemporaryDirectory() as directory, patch.object(probe.socket, 'create_connection', side_effect=AssertionError('network opened before output validation')):
            with self.assertRaises(FileExistsError):
                probe.collect('192.0.2.1', Path(directory))


if __name__ == '__main__':
    unittest.main()
