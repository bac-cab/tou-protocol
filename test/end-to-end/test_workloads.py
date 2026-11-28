"""Protocol workloads over loopback, with seeded Linux netem cases run as root."""

from contextlib import contextmanager
from dataclasses import dataclass
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import time
import uuid

import pytest


@dataclass(frozen=True)
class Case:
    name: str
    iterations: int
    msg_size: int
    timeout: int
    loss: float = 0
    duplicate: float = 0
    reorder: float = 0
    delay_ms: float = 10
    seed: int = 42


def cases():
    for name, counts, size, timeout, loss, duplicate in [
        ("basic", (10, 50, 100), 11, 30, 0, 0),
        ("small_loss", (10, 100, 500), 14, 60, 2, 0),
        ("small_duplicate", (10, 100, 500), 14, 60, 0, 2),
        ("high_loss", (10, 100, 500), 17, 60, 10, 0),
        ("high_duplicate", (10, 100, 500), 14, 60, 0, 10),
    ]:
        for count in counts:
            yield Case(f"{name}-{count}", count, size, timeout, loss, duplicate)
    for size in (100, 100_000, 5_000_000):
        yield Case(f"large_message-{size}", 2, size, 180, 2, 2, 1)


def find_binaries(*names):
    build = Path(__file__).resolve().parents[2] / "build"
    current = Path.cwd()
    preferred = [build / "debug", build / "release", build]
    if current.is_relative_to(build):
        preferred.insert(0, current)
    for directory in [*preferred, *(p.parent for p in sorted(build.rglob(names[0])))]:
        paths = tuple(directory / name for name in names)
        if all(path.is_file() and os.access(path, os.X_OK) for path in paths):
            return paths
    targets = " ".join(names)
    pytest.fail(
        f"Could not find executables ({targets}) in the same directory under {build}. "
        f"Run: cmake -S . -B build/debug && cmake --build build/debug --target {targets}",
        pytrace=False,
    )


@pytest.fixture(scope="session")
def echo_binaries():
    return find_binaries("echo_client", "echo_server")


@pytest.fixture(scope="session")
def parallel_binary():
    (binary,) = find_binaries("parallel_client_server")
    return str(binary)


@pytest.fixture(autouse=True)
def cleanup_on_sigterm():
    previous = signal.signal(signal.SIGTERM, lambda signum, _: sys.exit(128 + signum))
    try:
        yield
    finally:
        signal.signal(signal.SIGTERM, previous)


def netem_command(case):
    return ["tc", "qdisc", "add", "dev", "lo", "root", "netem",
            "delay", f"{case.delay_ms:g}ms", "loss", f"{case.loss:g}%",
            "duplicate", f"{case.duplicate:g}%", "reorder", f"{case.reorder:g}%",
            "seed", str(case.seed)]


@contextmanager
def namespace(name):
    subprocess.run(["ip", "netns", "add", name], check=True)
    try:
        subprocess.run(["ip", "-n", name, "link", "set", "lo", "up"], check=True)
        yield ["ip", "netns", "exec", name]
    finally:
        # Removing the namespace also removes its qdisc; host loopback is untouched.
        subprocess.run(["ip", "netns", "del", name], check=True)


def run_pair(prefix, commands, directory, timeout):
    processes = []
    deadline = time.monotonic() + timeout
    try:
        for role, cmd in commands:
            with (directory / f"{role}.log").open("wb") as log:
                processes.append(subprocess.Popen(prefix + cmd, stdout=log,
                                                   stderr=subprocess.STDOUT,
                                                   start_new_session=True))
        while True:
            codes = [process.poll() for process in processes]
            if any(code not in (None, 0) for code in codes):
                return f"process exit codes {dict(zip((role for role, _ in commands), codes))}"
            if all(code == 0 for code in codes):
                return None
            if time.monotonic() >= deadline:
                return f"timed out after {timeout}s"
            time.sleep(0.02)
    finally:
        for process in processes:
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        for process in processes:
            process.wait()


def echo_commands(case, binaries):
    client, server = map(str, binaries)
    common = [str(case.iterations), str(case.msg_size)]
    return [
        ("server", [server, "25000", "25001", *common]),
        ("client", [client, "25001", "25000", *common, str(case.seed)]),
    ]


def parallel_commands(case, binary):
    common = [str(case.iterations), str(case.msg_size), str(case.seed)]
    return [
        ("server", [binary, "25000", "25001", *common]),
        ("client", [binary, "25001", "25000", *common]),
    ]


def check_workload(case, commands, directory, prefix=()):
    settings = {"commands": dict(commands), "timeout": case.timeout}
    if prefix:
        settings["netem"] = netem_command(case)
    (directory / "settings.json").write_text(json.dumps(settings, indent=2) + "\n")
    error = run_pair(list(prefix), commands, directory, case.timeout)
    assert error is None, f"{error}; logs: {directory / "client.log"} {directory / "server.log"}"


@pytest.mark.parametrize("case", [Case("small", 10, 15, 15), Case("segmented", 2, 4096, 15)],
                         ids=lambda case: case.name)
def test_loopback(case, echo_binaries, tmp_path):
    check_workload(case, echo_commands(case, echo_binaries), tmp_path)


def test_loopback_parallel(parallel_binary, tmp_path):
    case = Case("parallel", 500, 15, 15)
    check_workload(case, parallel_commands(case, parallel_binary), tmp_path)


def check_netem(case, commands, directory):
    if sys.platform != "linux" or os.geteuid() != 0:
        pytest.skip("netem requires Linux and root with network namespace permissions")
    if any(shutil.which(tool) is None for tool in ("ip", "tc")):
        pytest.fail("Install iproute2 (ip and tc)", pytrace=False)

    name = f"protocol-test-{os.getpid()}-{uuid.uuid4().hex[:8]}"
    with namespace(name) as prefix:
        subprocess.run(prefix + netem_command(case), check=True)
        try:
            check_workload(case, commands, directory, prefix)
        finally:
            with (directory / "qdisc.log").open("w") as stats:
                subprocess.run(prefix + ["tc", "-s", "qdisc", "show", "dev", "lo"],
                               stdout=stats, stderr=subprocess.STDOUT)


@pytest.mark.parametrize("case", list(cases()), ids=lambda case: case.name)
def test_netem(case, echo_binaries, tmp_path):
    check_netem(case, echo_commands(case, echo_binaries), tmp_path)


@pytest.mark.parametrize("iterations", [10, 100, 500])
def test_netem_parallel(iterations, parallel_binary, tmp_path):
    case = Case("parallel", iterations, 15, 60)
    check_netem(case, parallel_commands(case, parallel_binary), tmp_path)


@pytest.mark.parametrize("iterations", [50_000])
def test_netem_performance(iterations, echo_binaries, tmp_path):
    # A 10 ms one-way delay alone would take about 1,000 s for this workload.
    case = Case("performance", iterations, 10, 120, loss=2, duplicate=2, reorder=1, delay_ms=0.1)
    check_netem(case, echo_commands(case, echo_binaries), tmp_path)
