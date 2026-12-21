#!/usr/bin/env python3
"""Boot the MiniOS ISO in QEMU, type commands and check the replies.

Usage: python3 tests/boot_test.py [iso] [qemu-binary]

Keys are sent through the QEMU monitor. Output is read from the serial port,
where MiniOS mirrors everything it prints.
"""

import datetime
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time

BOOT_TIMEOUT = 60
REPLY_TIMEOUT = 20
PROMPT = "minios:/root> "

KEYS = {
    " ": "spc", ".": "dot", ",": "comma", "/": "slash", "-": "minus",
    "+": "shift-equal", "*": "shift-8", "_": "shift-minus", "\n": "ret",
}


class MiniOS:
    def __init__(self, iso, qemu, workdir):
        self.log_path = os.path.join(workdir, "serial.log")
        monitor_path = os.path.join(workdir, "monitor")
        self.position = 0
        self.process = subprocess.Popen([
            qemu, "-cdrom", iso, "-m", "32M", "-display", "none",
            "-no-reboot", "-serial", "file:" + self.log_path,
            "-monitor", "unix:%s,server=on,wait=off" % monitor_path,
        ])
        self.monitor = socket.socket(socket.AF_UNIX)
        deadline = time.time() + REPLY_TIMEOUT
        while True:
            try:
                self.monitor.connect(monitor_path)
                break
            except OSError:
                if time.time() > deadline:
                    raise
                time.sleep(0.1)
        # QEMU stops reading keys if nobody reads its replies
        threading.Thread(target=self._drain, daemon=True).start()

    def _drain(self):
        try:
            while self.monitor.recv(65536):
                pass
        except OSError:
            pass

    def output(self):
        try:
            with open(self.log_path, "rb") as f:
                return f.read().decode("utf-8", "replace").replace("\r", "")
        except FileNotFoundError:
            return ""

    def key(self, name):
        self.monitor.sendall(("sendkey %s 10\n" % name).encode())
        time.sleep(0.04)

    def type(self, text):
        for ch in text:
            self.key("shift-" + ch.lower() if ch.isupper() else KEYS.get(ch, ch))

    def wait_for(self, pattern, timeout=REPLY_TIMEOUT):
        """Wait for new output matching `pattern`; return the text up to it."""
        deadline = time.time() + timeout
        while True:
            new = self.output()[self.position:]
            match = re.search(pattern, new)
            if match:
                self.position += match.end()
                return new[:match.end()]
            if time.time() > deadline or self.process.poll() is not None:
                raise AssertionError("did not see %r, got:\n%s" % (pattern, new))
            time.sleep(0.05)

    def run(self, command):
        """Run a shell command and return what it printed."""
        self.type(command + "\n")
        self.wait_for(re.escape(command) + r"\n")
        return self.wait_for(re.escape(PROMPT))[:-len(PROMPT)]


def expect(text, wanted):
    assert wanted in text, "expected %r in:\n%s" % (wanted, text)


def test_boot(vm):
    text = vm.wait_for(re.escape(PROMPT), BOOT_TIMEOUT)
    assert text.count("[ OK ]") == 8, "a subsystem did not start:\n" + text


def test_files(vm):
    expect(vm.run("new a.txt"), "Created: /root/a.txt")
    vm.type("write a.txt\n")
    vm.wait_for("Enter text: ")
    vm.type("one two\n")
    vm.wait_for(re.escape(PROMPT))
    expect(vm.run("see a.txt"), "one two")
    expect(vm.run("cnt a.txt"), "Words : 2")


def test_calc(vm):
    expect(vm.run("calc -5 + 3"), "Result: -2")


def test_long_input(vm):
    expect(vm.run("todo add " + "a" * 200), "Task added.")
    expect(vm.run("calc 1+" + "1" * 200), "Invalid expression")
    expect(vm.run("laf"), "1 item(s)")


def test_directories(vm):
    vm.run("mkd d")
    vm.run("new d/x.txt")
    expect(vm.run("deld d"), "not empty")


def test_editor_cursor(vm):
    vm.type("edit e.txt\n")
    vm.wait_for("Save & Quit")
    vm.type("hllo\nend")
    for name in ("up", "left", "left"):     # to "h|llo"
        vm.key(name)
    vm.type("e")
    for name in ("down", "right", "right", "backspace"):  # to "end|"
        vm.key(name)
    vm.key("esc")
    vm.wait_for(re.escape(PROMPT))
    expect(vm.run("see e.txt"), "\nhello\nen\n")


def test_date(vm):
    text = vm.run("date")
    match = re.search(r"\d{4}-\d\d-\d\d \d\d:\d\d:\d\d", text)
    assert match, "no date in:\n" + text
    shown = datetime.datetime.strptime(match.group(), "%Y-%m-%d %H:%M:%S")
    now = datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None)
    assert abs((now - shown).total_seconds()) < 60, "wrong time: " + text


def test_power_off(vm):
    vm.type("bye\n")
    vm.process.wait(REPLY_TIMEOUT)
    assert vm.process.returncode == 0


# In order: one machine runs them all, and power off has to come last
TESTS = [test_boot, test_files, test_calc, test_long_input, test_directories,
         test_editor_cursor, test_date, test_power_off]


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else "iso/minios.iso"
    qemu = sys.argv[2] if len(sys.argv) > 2 else "qemu-system-i386"
    with tempfile.TemporaryDirectory() as workdir:
        vm = MiniOS(iso, qemu, workdir)
        try:
            for test in TESTS:
                try:
                    test(vm)
                except (AssertionError, subprocess.TimeoutExpired) as error:
                    print("FAIL  %s\n%s" % (test.__name__, error))
                    print("----- full output -----\n" + vm.output())
                    return 1
                print("ok    " + test.__name__, flush=True)
        finally:
            if vm.process.poll() is None:
                vm.process.kill()
                vm.process.wait()
    print("All %d tests passed." % len(TESTS))
    return 0


if __name__ == "__main__":
    sys.exit(main())
