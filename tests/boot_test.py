#!/usr/bin/env python3
"""Boot the MiniOS ISO in QEMU, type commands and check the replies.

Usage: python3 tests/boot_test.py [iso] [qemu-binary] [program-directory]

Keys are sent through the QEMU monitor. Output is read from the serial port,
where MiniOS mirrors everything it prints. Several machines run side by side,
some with a new disk and one without a disk.
"""

import concurrent.futures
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
TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools")
MAKE_DISK = os.path.join(TOOLS, "make_disk.sh")
INSTALL = os.path.join(TOOLS, "install_programs.sh")
CRASHES = ["null", "kernel", "code", "port", "divide", "fpu", "stack"]
BIG_TEXT = "".join("line %d of a big file\n" % i for i in range(1, 12001))

KEYS = {
    " ": "spc", ".": "dot", ",": "comma", "/": "slash", "-": "minus",
    "+": "shift-equal", "*": "shift-8", "_": "shift-minus", "\n": "ret", "&": "shift-7",
}


class MiniOS:
    def __init__(self, iso, qemu, workdir, ram="32M", disk=None):
        os.makedirs(workdir)
        self.disk = disk
        self.log_path = os.path.join(workdir, "serial.log")
        monitor_path = os.path.join(workdir, "monitor")
        self.position = 0
        self.process = subprocess.Popen([
            qemu, "-cdrom", iso, "-boot", "d", "-m", ram, "-display", "none",
            "-no-reboot", "-serial", "file:" + self.log_path,
            "-monitor", "unix:%s,server=on,wait=off" % monitor_path,
        ] + (["-drive", "file=%s,format=raw,if=ide,index=0" % disk] if disk else []))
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


def linux(*command):
    """Run a disk tool on this computer; return its output."""
    env = dict(os.environ, PATH=os.environ["PATH"] + ":/usr/sbin:/sbin")
    result = subprocess.run(command, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    text = result.stdout.decode("utf-8", "replace")
    assert result.returncode == 0, "%s failed:\n%s" % (command[0], text)
    return text


def boot(vm):
    text = vm.wait_for(re.escape(PROMPT), BOOT_TIMEOUT)
    assert text.count("[ OK ]") == 8, "a subsystem did not start:\n" + text
    return text


def test_boot(vm):
    expect(boot(vm), "Filesystem on disk (FAT16)")


def test_boot_without_disk(vm):
    text = boot(vm)
    expect(text, "32 MB RAM")
    expect(text, "Filesystem in RAM")
    expect(vm.run("disk"), "lost at power off")


def test_all_ram(vm):
    expect(boot(vm), "128 MB RAM")
    free = int(re.search(r"RAM free +: (\d+) KB", vm.run("memo")).group(1))
    assert free > 120 * 1024, "only %d KB free" % free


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
    expect(vm.run("wrt ok"), "ok")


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


def test_big_file(vm):
    """The file was put on the disk by Linux; Linux checks the copy later."""
    expect(vm.run("cpy /Big_Text_From_Linux.txt Copy_With_Long_Name.txt"), "Copied")
    expect(vm.run("cnt Copy_With_Long_Name.txt"),
           "Lines : 12000\nWords : 72000\nBytes : %d" % len(BIG_TEXT))
    expect(vm.run("btm Copy_With_Long_Name.txt 1"), "Line 12000: line 12000 of a big file")


def test_paths(vm):
    expect(vm.run("see ../root//d/.././a.txt"), "one two")
    expect(vm.run("new " + "a" * 70 + ".txt"), "path too long")


def test_programs(vm):
    boot(vm)
    expect(vm.run("hello big world"), "Hello big world from program 2!")
    expect(vm.run("run hello"), "Hello from program 2!")
    expect(vm.run("nothing"), "Unknown command")
    expect(vm.run("run /Big_Text_From_Linux.txt"), "not a program")


def test_program_files(vm):
    vm.run("laf")               # the shell keeps the memory it needs for this
    before = vm.run("memo")
    expect(vm.run("bigfile data.bin 3000"), "Wrote and checked 3000 KB.")
    expect(vm.run("laf"), "(3072000 bytes)")
    assert vm.run("memo") == before, "memory was not given back"


def test_keyboard_program(vm):
    vm.type("guess\n")
    low, high = 1, 100
    while True:
        guess = (low + high) // 2
        vm.wait_for("Your guess: ")
        vm.type("%d\n" % guess)
        answer = vm.wait_for(r"Higher|Lower|Right")
        if answer.endswith("Right"):
            break
        if answer.endswith("Higher"):
            low = guess + 1
        else:
            high = guess - 1
    vm.wait_for(re.escape(PROMPT))


def test_disk_is_shared(vm):
    """The shell can use files while programs write large ones."""
    vm.type("bigfile big.bin 4000 &\nbigfile big2.bin 4000 &\n"
            "new s.txt\nwrite s.txt\nshared\nsee s.txt\n")
    # The order depends on how fast the disk is
    for part in ("\nshared\n", "Wrote and checked 4000 KB(.|\n)*Wrote and checked 4000 KB"):
        vm.wait_for("(?=(.|\n)*%s)" % part)
    vm.type("\n")
    vm.wait_for("(finished(.|\n)*){2}" + re.escape(PROMPT))
    expect(vm.run("see s.txt"), "shared")


def test_crashing_programs(vm):
    boot(vm)
    for how in CRASHES:
        text = vm.run("crash " + how)
        expect(text, "crash crashed: ")
        assert "Still running" not in text, text
    expect(vm.run("crash call"), "The kernel refused all bad calls.")


def test_multitasking(vm):
    expect(vm.run("spin &"), "[2] spin started")
    vm.wait_for("Spinning.*\n")
    expect(vm.run("counter 4 &"), "[3] counter started")
    # The shell answers while both run, and the counter gets its turns. Its
    # output can end up in the middle of what is typed.
    vm.type("calc 20 + 22\n")
    vm.wait_for("Result: 42")
    vm.wait_for("counter 4\n")
    time.sleep(1)
    text = vm.run("tasks")
    expect(text, "[2] spin")
    expect(text, "[3] counter finished.")
    vm.type("spin\n")
    vm.wait_for("Spinning.*\n")
    vm.key("ctrl-c")
    expect(vm.wait_for(re.escape(PROMPT)), "spin stopped.")
    expect(vm.run("kill 2"), "[2] spin stopped.")
    text = vm.run("tasks")
    assert "spin" not in text and "[1] shell" in text, text


def test_shell_restart(vm):
    """The shell is only a program: without it, the rest goes on."""
    vm.type("kill 1\n")
    vm.wait_for("Starting a new shell.")
    vm.wait_for(re.escape(PROMPT))
    expect(vm.run("calc 1 + 1"), "Result: 2")
    vm.type("exit\n")
    vm.wait_for("Starting a new shell.")
    vm.wait_for(re.escape(PROMPT))
    expect(vm.run("crash null"), "crash crashed: ")


def test_editor_holds_output(vm):
    vm.run("counter 6 &")
    vm.type("edit f.txt\n")
    vm.wait_for("Save & Quit")
    time.sleep(1.5)
    assert "counter" not in vm.output()[vm.position:], "text over the editor"
    vm.key("esc")
    vm.wait_for("counter 6\n")
    time.sleep(1)
    vm.type("\n")
    vm.wait_for("counter finished")


def test_big_file_on_linux(vm):
    copied = linux("mcopy", "-i", vm.disk, "::/root/Copy_With_Long_Name.txt", "-")
    assert copied == BIG_TEXT, "the copy differs from the original"


def test_power_off(vm):
    vm.type("bye\n")
    vm.process.wait(REPLY_TIMEOUT)
    assert vm.process.returncode == 0
    if vm.disk:
        linux("fsck.fat", "-n", vm.disk)


def test_after_reboot(vm):
    boot(vm)
    expect(vm.run("see a.txt"), "one two")
    expect(vm.run("see e.txt"), "\nhello\nen\n")
    expect(vm.run("del d/x.txt"), "Deleted")
    expect(vm.run("deld d"), "Directory deleted")


# Each list runs in order on one machine
FILE_TESTS = [test_boot, test_files, test_directories, test_paths,
              test_editor_cursor, test_power_off]
REBOOT_TESTS = [test_after_reboot, test_power_off]
RAM_TESTS = [test_all_ram, test_big_file, test_power_off, test_big_file_on_linux]
PROGRAM_TESTS = [test_programs, test_program_files, test_keyboard_program,
                 test_disk_is_shared, test_power_off]
TASK_TESTS = [test_crashing_programs, test_multitasking, test_shell_restart,
              test_editor_holds_output, test_power_off]
NO_DISK_TESTS = [test_boot_without_disk, test_files, test_calc,
                 test_long_input, test_directories, test_date, test_power_off]


def run_tests(tests, *machine, **options):
    """Run tests on one machine. Returns True if all passed."""
    vm = MiniOS(*machine, **options)
    try:
        for test in tests:
            try:
                test(vm)
            except (AssertionError, subprocess.TimeoutExpired) as error:
                print("FAIL  %s\n%s\n----- full output -----\n%s"
                      % (test.__name__, error, vm.output()), flush=True)
                return False
            print("ok    " + test.__name__, flush=True)
    finally:
        if vm.process.poll() is None:
            vm.process.kill()
            vm.process.wait()
    return True


def new_disk(workdir, name, programs):
    disk = os.path.join(workdir, name)
    big = disk + ".txt"
    linux(MAKE_DISK, disk, "16M")
    with open(big, "w") as f:
        f.write(BIG_TEXT)
    linux("mcopy", "-i", disk, big, "::/Big_Text_From_Linux.txt")
    linux(INSTALL, disk, *[os.path.join(programs, name)
                           for name in sorted(os.listdir(programs))])
    return disk


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else "iso/minios.iso"
    qemu = sys.argv[2] if len(sys.argv) > 2 else "qemu-system-i386"
    programs = sys.argv[3] if len(sys.argv) > 3 else "build/bin"
    with tempfile.TemporaryDirectory() as workdir:
        def machine(name, tests, **options):
            return run_tests(tests, iso, qemu, os.path.join(workdir, name), **options)

        def files():
            disk = new_disk(workdir, "files.img", programs)
            return (machine("files", FILE_TESTS, disk=disk) and
                    machine("reboot", REBOOT_TESTS, disk=disk))

        def ram():
            disk = new_disk(workdir, "ram.img", programs)
            return machine("ram", RAM_TESTS, disk=disk, ram="128M")

        def run_programs():
            disk = new_disk(workdir, "programs.img", programs)
            return machine("programs", PROGRAM_TESTS, disk=disk)

        def tasks():
            disk = new_disk(workdir, "tasks.img", programs)
            return machine("tasks", TASK_TESTS, disk=disk)

        def no_disk():
            return machine("no-disk", NO_DISK_TESTS)

        groups = [files, ram, run_programs, tasks, no_disk]
        with concurrent.futures.ThreadPoolExecutor(len(groups)) as pool:
            passed = all(list(pool.map(lambda group: group(), groups)))
    print("All tests passed." if passed else "Some tests FAILED.")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
