"""Minimal independent native build/ABI support; never opens hardware."""

import ctypes as c
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


class Sample(c.Structure):
    _fields_ = [("sample_us", c.c_uint64), ("bus_duration_us", c.c_uint32),
                ("raw_angle", c.c_uint16), ("valid", c.c_bool)]


class Diagnostic(c.Structure):
    _fields_ = [("status_time_us", c.c_uint64), ("quality_time_us", c.c_uint64),
                ("magnitude", c.c_uint16), ("status", c.c_uint8), ("automatic_gain", c.c_uint8),
                ("status_present", c.c_bool), ("quality_present", c.c_bool), ("magnet_ok", c.c_bool)]


class Rotation(c.Structure):
    _fields_ = [("speed_center_us", c.c_uint64), ("acceleration_center_us", c.c_uint64),
                ("angle_mdeg", c.c_uint32), ("phase", c.c_uint32),
                ("speed_mdeg_per_second", c.c_int32), ("acceleration_mdeg_per_second_squared", c.c_int32),
                ("angle_valid", c.c_bool), ("speed_valid", c.c_bool),
                ("acceleration_valid", c.c_bool), ("acceleration_updated", c.c_bool)]


class Counts(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in ("cycles", "native_errors", "slow_reads", "magnet_errors",
                                               "timing_errors", "core_errors", "publish_drops", "skipped")] + [("phase_entries", c.c_uint32 * 7)]


class Input(c.Structure):
    _fields_ = [("scheduled_us", c.c_uint64), ("start_us", c.c_uint64), ("end_us", c.c_uint64),
                ("native_error", c.c_int32), ("skipped", c.c_uint32), ("raw", c.c_uint16), ("status", c.c_uint8)]


class Value(c.Structure):
    _fields_ = [("sample", Sample), ("diagnostic", Diagnostic), ("rotation", Rotation), ("counts", Counts),
                ("scheduled_us", c.c_uint64), ("start_us", c.c_uint64), ("copy_us", c.c_uint64),
                ("age_us", c.c_uint32), ("core_us", c.c_uint32), ("cycle_us", c.c_uint32),
                ("native_error", c.c_int32), ("admission_error", c.c_int32)]


class Store(c.Structure):
    _fields_ = [("word", c.c_uint32), ("value", Value)]


class Metrics(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in ("free_bytes", "minimum_bytes", "largest_bytes", "main_stack_bytes",
                                               "service_stack_bytes", "copy_cost_us", "encode_previous_us", "tx_previous_us", "busy",
                                               "close_last_us", "close_maximum_us", "close_errors")]


class HttpMetrics(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in ("heap_free_bytes", "heap_minimum_bytes", "heap_largest_bytes", "http_stack_free_bytes")]


class CloseMetrics(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in ("last_us", "maximum_us", "errors")]


class Frame(c.Structure):
    _fields_ = [(name, c.c_uint32) for name in ("sequence", "length", "index", "dropped")]


class Service(c.Structure):
    _fields_ = [("frame", Frame), ("next_report_us", c.c_uint64), ("last_activation_us", c.c_uint64),
                ("record", c.c_uint8 * 768), ("scratch", c.c_uint8 * 64)]


Writer = c.CFUNCTYPE(c.c_int32, c.c_void_p, c.c_uint32)


class Native:
    def __init__(self):
        compiler = os.environ.get("CALIBRATION_TEST_CC") or str(Path.home() / "Documents/Codex/work/treadmill-etape02/work/tools/llvm-mingw-20240619-ucrt-x86_64/bin/clang.exe")
        main = ROOT / "testbench/as5600_onboard/main"
        self.temporary = tempfile.TemporaryDirectory(prefix="onboard-independent-")
        library = Path(self.temporary.name) / "onboard.dll"
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic"]
        flags += ["-I" + str(ROOT / name) for name in (
            "testbench/as5600_onboard/main", "firmware/components/rotation_core/include",
            "firmware/components/bench_types/include", "firmware/main/include")]
        source = main / "onboard.c"
        sources = [source, ROOT / "firmware/components/rotation_core/rotation_core.c",
                   ROOT / "firmware/main/bench_sensor_diag_frame.c"]
        if (main / "onboard_json.c").is_file():
            sources += [main / "onboard_json.c", ROOT / "firmware/main/bench_network_deadline.c"]
        try:
            layouts = subprocess.run([compiler, *flags, "-Xclang", "-fdump-record-layouts-complete",
                                      "-fsyntax-only", str(source)], check=True, capture_output=True, text=True).stdout
            if (main / "onboard_json.c").is_file():
                layouts += subprocess.run([compiler, *flags, "-Xclang", "-fdump-record-layouts-complete",
                                          "-fsyntax-only", str(main / "onboard_json.c")], check=True, capture_output=True, text=True).stdout
            subprocess.run([compiler, *flags, "-shared", *map(str, sources), "-o", str(library)],
                           check=True, capture_output=True, text=True)
        except subprocess.CalledProcessError as error:
            raise RuntimeError(error.stdout + error.stderr) from error
        blocks = layouts.split("*** Dumping AST Record Layout")
        header = (main / "onboard.h").read_text(encoding="utf-8")
        aliases = {}
        for match in re.finditer(r"typedef struct\s*\{.*?\}\s*(\w+);", header, re.S):
            line = header[:match.start()].count("\n") + 1
            aliases[match[1]] = next(block for block in blocks if len(block.splitlines()) > 1 and f"onboard.h:{line}:" in block.splitlines()[1])
        if (main / "onboard_json.h").is_file():
            json_header = (main / "onboard_json.h").read_text(encoding="utf-8")
            for match in re.finditer(r"typedef struct\s*\{.*?\}\s*(\w+);", json_header, re.S):
                line = json_header[:match.start()].count("\n") + 1
                aliases[match[1]] = next(block for block in blocks if len(block.splitlines()) > 1 and f"onboard_json.h:{line}:" in block.splitlines()[1])
        aliases.update({name: next(block for block in blocks if "struct " + tag + "\n" in block)
                        for name, tag in (("sample", "sensor_sample"), ("diagnostic", "sensor_diagnostic"),
                                          ("rotation", "rotation_result"), ("frame", "bench_sensor_frame_state"))})
        public = [("onboard_counts_t", Counts), ("onboard_input_t", Input), ("onboard_value_t", Value),
                  ("onboard_store_t", Store), ("onboard_metrics_t", Metrics), ("onboard_service_t", Service),
                  ("sample", Sample), ("diagnostic", Diagnostic), ("rotation", Rotation), ("frame", Frame)]
        if (main / "onboard_json.h").is_file():
            public += [("onboard_http_metrics_t", HttpMetrics), ("onboard_close_metrics_t", CloseMetrics)]
        self.layouts = {}
        for name, structure in public:
            block = aliases[name]
            size, alignment = map(int, re.search(r"\[sizeof=(\d+), align=(\d+)\]", block).groups())
            assert (size, alignment) == (c.sizeof(structure), c.alignment(structure)), name
            for field, _ in structure._fields_:
                actual = re.search(r"^\s*(\d+) \|[^\n]*\b" + field + "$", block, re.M)
                assert actual is not None and int(actual[1]) == getattr(structure, field).offset, (name, field)
            self.layouts[name] = {"size": size, "alignment": alignment}
        owner_size, owner_align = map(int, re.search(r"\[sizeof=(\d+), align=(\d+)\]", aliases["onboard_owner_t"]).groups())
        self.owner_counts_offset = int(re.search(r"^\s*(\d+) \|[^\n]*\bcounts$", aliases["onboard_owner_t"], re.M)[1])
        assert owner_align <= 8
        self.Owner = c.c_uint64 * ((owner_size + 7) // 8)
        self.lib = c.CDLL(str(library))
        signatures = {
            "onboard_init": ([c.c_void_p], c.c_int32),
            "onboard_step": ([c.c_void_p, c.POINTER(Input), c.POINTER(Value)], c.c_int32),
            "onboard_publish": ([c.POINTER(Store), c.POINTER(Value)], c.c_int32),
            "onboard_copy": ([c.POINTER(Store), c.POINTER(Value)], c.c_int32),
            "onboard_project": ([c.POINTER(Value), c.c_uint64], None),
            "onboard_count_add": ([c.c_uint32, c.c_uint32], c.c_uint32),
            "onboard_due": ([c.c_uint64, c.c_uint64, c.POINTER(c.c_uint32)], c.c_uint64),
            "onboard_flags": ([c.POINTER(Value)], c.c_uint32),
            "onboard_service_tick": ([c.POINTER(Service), c.c_uint64, c.POINTER(Value), c.POINTER(Metrics), Writer], c.c_int32),
            "bench_sensor_frame_encode": ([c.c_void_p, c.c_uint32, c.c_uint32, c.c_uint32,
                                             c.c_void_p, c.c_uint32, c.POINTER(c.c_uint32)], c.c_int32),
        }
        if (main / "onboard_json.c").is_file():
            signatures.update({
                "onboard_json_encode": ([c.POINTER(Value), c.POINTER(HttpMetrics), c.c_void_p, c.c_uint32, c.POINTER(c.c_uint32)], c.c_int32),
                "bench_network_deadline_start": ([c.c_int64, c.POINTER(c.c_int64)], c.c_int32),
                "bench_network_deadline_remaining": ([c.c_int64, c.c_int64, c.POINTER(c.c_uint32)], c.c_int32),
                "onboard_socket_budget": ([c.c_uint32, c.POINTER(c.c_uint32)], c.c_int32),
                "onboard_close_record": ([c.POINTER(CloseMetrics), c.c_int64, c.c_int64, c.c_int32], None),
                "onboard_close_read": ([c.POINTER(CloseMetrics), c.POINTER(Metrics)], None),
            })
        for name, (arguments, result) in signatures.items():
            getattr(self.lib, name).argtypes = arguments
            getattr(self.lib, name).restype = result

    def close(self):
        import _ctypes
        _ctypes.FreeLibrary(self.lib._handle)
        self.temporary.cleanup()
