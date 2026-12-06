import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pexpect
import pytest

sys.path.insert(0, str(Path(__file__).parent))

ROOT = Path(__file__).resolve().parents[2]
IMAGES = Path(os.environ.get("GATEKEEPER_IMAGES", ROOT / "output/qemu/images"))
LOGS = Path(os.environ.get("GATEKEEPER_LOGS", ROOT / "build/qemu-logs"))
HTTP_PORT = 8000
PROMPT = "GK# "


class Vm:
    def __init__(self, disk):
        LOGS.mkdir(parents=True, exist_ok=True)
        self.log = open(LOGS / "console.log", "a", encoding="utf-8")
        args = [
            "-M", "virt", "-cpu", "cortex-a53", "-smp", "2", "-m", "1024", "-nographic",
            "-bios", str(IMAGES / "u-boot.bin"),
            "-drive", f"file={disk},if=none,format=raw,id=hd0",
            "-device", "virtio-blk-device,drive=hd0",
            "-netdev", "user,id=eth0", "-device", "virtio-net-device,netdev=eth0",
        ]
        self.p = pexpect.spawn("qemu-system-aarch64", args, encoding="utf-8", codec_errors="replace", timeout=120)
        self.p.logfile_read = self.log
        self.boots = []

    def wait_login(self, until=None, timeout=600):
        while True:
            i = self.p.expect([r"gatekeeper: booting slot ([AB])", "gatekeeper login:"], timeout=timeout)
            if i == 0:
                self.boots.append(self.p.match.group(1))
            elif until is None or (self.boots and self.boots[-1] == until):
                break
        self.p.sendline("root")
        self.p.expect(r"# ")
        self.p.sendline(f"stty -echo; export SYSTEMD_PAGER=cat SYSTEMD_COLORS=0 PS1='{PROMPT}'")
        self.p.expect(PROMPT)

    def run(self, cmd, timeout=120, check=True):
        self.p.sendline(f"{cmd}; echo __RC=$?__")
        self.p.expect(r"__RC=(\d+)__", timeout=timeout)
        out = self.p.before
        rc = int(self.p.match.group(1))
        self.p.expect(PROMPT, timeout=10)
        out = re.sub(r"\x1b\[[0-9;]*[A-Za-z]", "", out).replace("\r", "").strip()
        if check and rc != 0:
            raise AssertionError(f"`{cmd}` exited {rc}:\n{out}")
        return out

    def wait_for(self, cmd, expect, timeout=120):
        out = ""
        for _ in range(timeout):
            out = self.run(cmd, check=False)
            if expect in out:
                return out
            self.run("sleep 1")
        raise AssertionError(f"`{cmd}` never showed {expect!r}, last output:\n{out}")

    def reboot(self, until=None):
        self.p.sendline("reboot")
        self.wait_login(until=until)

    def close(self):
        self.p.terminate(force=True)
        self.log.close()


@pytest.fixture(scope="session")
def disk(tmp_path_factory):
    d = tmp_path_factory.mktemp("vm") / "disk.img"
    subprocess.run(["cp", "--sparse=always", str(IMAGES / "disk.img"), str(d)], check=True)
    return d


@pytest.fixture(scope="session")
def bundle_server():
    srv = subprocess.Popen(
        [sys.executable, "-m", "http.server", str(HTTP_PORT), "--bind", "127.0.0.1", "--directory", str(IMAGES)],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    yield f"http://10.0.2.2:{HTTP_PORT}"
    srv.terminate()


@pytest.fixture(scope="session")
def vm(disk):
    if not shutil.which("qemu-system-aarch64"):
        pytest.skip("qemu-system-aarch64 not installed")
    v = Vm(disk)
    v.wait_login()
    yield v
    v.close()
