#!/usr/bin/env python3
"""Boot the MiniOS ISO in QEMU, type commands and check the replies.

Usage: python3 tests/boot_test.py [iso] [qemu-binary] [program-directory] [kernel]

Keys and mouse movements are sent through the QEMU monitor. Output is read
from the serial port, where MiniOS mirrors everything it prints; what windows
look like is checked on screenshots. Several machines run side by side, with
and without a disk. One starts [kernel] without GRUB and so in text mode.
"""

import array
import concurrent.futures
import datetime
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import wave

BOOT_TIMEOUT = 60
REPLY_TIMEOUT = 20
PROMPT = "minios:/root> "
TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools")
MAKE_DISK = os.path.join(TOOLS, "make_disk.sh")
INSTALL = os.path.join(TOOLS, "install_programs.sh")
CRASHES = ["null", "kernel", "code", "port", "divide", "fpu", "stack"]
BLUE, GREY, RED = (0x2F, 0x6F, 0xDE), (0x5A, 0x64, 0x72), (0xD6, 0x45, 0x41)
BUTTONS = {"Terminal": (40, 752), "Files": (120, 752), "Notepad": (190, 752),
           "Clock": (260, 752), "Snake": (322, 752)}
BIG_TEXT = "".join("line %d of a big file\n" % i for i in range(1, 12001))

KEYS = {
    " ": "spc", ".": "dot", ",": "comma", "/": "slash", "-": "minus",
    "+": "shift-equal", "*": "shift-8", "_": "shift-minus", "\n": "ret", "&": "shift-7",
}


class MiniOS:
    def __init__(self, iso, qemu, workdir, ram="32M", disk=None, kernel=None,
                 sound=None):
        os.makedirs(workdir)
        self.disk = disk
        self.sound = sound
        self.log_path = os.path.join(workdir, "serial.log")
        monitor_path = os.path.join(workdir, "monitor")
        self.position = 0
        self.picture_path = os.path.join(workdir, "screen.ppm")
        self.mouse = (512, 384)         # MiniOS starts it in the middle
        self.process = subprocess.Popen([
            qemu, "-m", ram, "-display", "none",
            "-no-reboot", "-serial", "file:" + self.log_path,
            "-monitor", "unix:%s,server=on,wait=off" % monitor_path,
        ] + (["-kernel", kernel] if kernel else ["-cdrom", iso, "-boot", "d"])
          + (["-drive", "file=%s,format=raw,if=ide,index=0" % disk] if disk else [])
          + (["-audiodev", "wav,id=sound,path=" + sound, "-device", "AC97,audiodev=sound"]
             if sound else []))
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

    def command(self, text):
        self.monitor.sendall((text + "\n").encode())
        time.sleep(0.04)

    def key(self, name):
        self.command("sendkey %s 10" % name)

    def move(self, x, y):
        while self.mouse != (x, y):
            step = [max(-100, min(100, to - at)) for to, at in zip((x, y), self.mouse)]
            self.command("mouse_move %d %d" % tuple(step))
            self.mouse = (self.mouse[0] + step[0], self.mouse[1] + step[1])

    def click(self, x, y, to=None):
        """Click, or drag to another place."""
        self.move(x, y)
        self.command("mouse_button 1")
        if to:
            self.move(*to)
        self.command("mouse_button 0")

    def colors(self, *points):
        """Colours of some points on the screen."""
        if os.path.exists(self.picture_path):
            os.remove(self.picture_path)
        self.command("screendump " + self.picture_path)
        deadline = time.time() + REPLY_TIMEOUT
        while time.time() < deadline:
            try:
                with open(self.picture_path, "rb") as f:
                    header, size, depth, data = f.read().split(b"\n", 3)
                width, height = map(int, size.split())
                if len(data) == width * height * 3:
                    return [tuple(data[(y * width + x) * 3:][:3]) for x, y in points]
            except (OSError, ValueError):
                pass
            time.sleep(0.05)
        raise AssertionError("no screenshot")

    def wait_for_color(self, point, color):
        deadline = time.time() + REPLY_TIMEOUT
        while self.colors(point)[0] != color:
            assert time.time() < deadline, "%s is %s, not %s" % (point, self.colors(point)[0], color)
            time.sleep(0.05)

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
    assert text.count("[ OK ]") == (9 if vm.sound else 8), "a subsystem did not start:\n" + text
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
    expect(vm.run("crash null"), "crash crashed: ")


def test_windows(vm):
    boot(vm)
    vm.wait_for_color((500, 30), BLUE)              # title bar of the terminal
    vm.click(*BUTTONS["Terminal"])
    vm.wait_for(re.escape(PROMPT))
    vm.wait_for_color((500, 58), BLUE)
    assert vm.colors((500, 30)) == [GREY], "the first window is still active"
    expect(vm.run("wrt second"), "second")

    vm.click(300, 60, to=(420, 360))                # drag it by its title bar
    vm.wait_for_color((620, 358), BLUE)
    vm.click(300, 200)                              # activate the first one
    vm.wait_for_color((500, 30), BLUE)
    text = vm.run("tasks")
    expect(text, "[1] shell                    running")
    expect(text, "[2] shell                    waiting")

    vm.click(815, 364)                              # close the second one
    vm.wait_for_color((750, 500), vm.colors((1000, 500))[0])
    assert "[2]" not in vm.run("tasks")


def test_resize(vm):
    """Resize and minimize a terminal, then a window that a program draws."""
    boot(vm)
    vm.wait_for_color((500, 30), BLUE)
    vm.click(681, 200, to=(880, 200))               # the right border
    vm.wait_for_color((800, 30), BLUE)
    vm.click(300, 433, to=(300, 230))               # the bottom border
    vm.wait_for_color((300, 400), vm.colors((20, 400))[0])
    text = "abcdefghij" * 10                        # longer than a row used to be
    vm.type("wrt " + text)
    for _ in range(3):
        vm.key("left")
    vm.key("backspace")
    vm.type("G\n")
    vm.wait_for(text[:-4] + "Ghij\n" + re.escape(PROMPT))

    vm.type("edit big.txt\n")                       # a full-screen program notices it
    vm.wait_for("MiniEdit")
    time.sleep(0.5)
    vm.click(874, 200, to=(700, 200))
    vm.wait_for("MiniEdit")
    vm.key("esc")
    vm.wait_for(re.escape(PROMPT))

    vm.click(400, 752)                              # its button in the taskbar
    vm.wait_for_color((500, 30), vm.colors((20, 30))[0])
    vm.click(400, 752)
    vm.wait_for_color((500, 30), BLUE)
    vm.click(662, 36)                               # its own button
    vm.wait_for_color((500, 30), vm.colors((20, 30))[0])

    vm.click(*BUTTONS["Clock"])
    vm.wait_for_color((200, 60), BLUE)
    face = (0xF4, 0xF1, 0xEA)
    vm.wait_for_color((195, 104), face)
    vm.click(290, 328, to=(690, 728))               # the bottom right corner
    vm.wait_for_color((432, 133), face)
    vm.key("alt-f4")
    vm.wait_for_color((432, 133), vm.colors((20, 133))[0])
    vm.click(400, 752)


def test_copy_and_paste(vm):
    """From a terminal to Notepad, and from there back to the terminal."""
    boot(vm)
    vm.wait_for_color((500, 30), BLUE)
    vm.type("cls\n")
    time.sleep(0.5)
    vm.type("wrt copied text")
    vm.click(40 + 14 * 8 + 4, 56, to=(40 + 28 * 8 + 4, 56))    # "wrt copied text"
    vm.key("ctrl-c")
    vm.key("ctrl-v")                                # "wrt copied textwrt copied text"
    vm.type("\n")
    vm.wait_for("\ncopied textwrt copied text\n")

    vm.click(*BUTTONS["Notepad"])                   # its content starts at 68, 76
    vm.wait_for_color((300, 60), BLUE)
    vm.key("ctrl-v")
    vm.type("\nab\ncd ")
    vm.key("ctrl-z")                                # takes back the space
    vm.key("home")
    vm.key("shift-up")
    vm.key("ctrl-x")                                # "ab" and the end of the line
    vm.key("end")
    vm.key("ctrl-v")
    vm.key("ctrl-s")
    vm.type("pasted.txt\n")
    vm.wait_for_color((100, 484), (0x2A, 0x33, 0x3F))
    vm.key("ctrl-a")
    vm.key("ctrl-c")
    vm.key("alt-f4")                                # nothing to save: no question
    expect(vm.run("see pasted.txt"), "wrt copied text\ncdab\n")

    vm.key("ctrl-v")                                # runs the first line
    vm.wait_for("copied text\n(.|\n)*cdab(.|\n)*Unknown command")
    vm.wait_for(re.escape(PROMPT))

    vm.type("run notepad pasted.txt &\n")
    vm.wait_for("started")
    time.sleep(0.7)
    vm.key("x")
    vm.key("alt-f4")                                # asks whether to save
    vm.key("y")
    vm.wait_for_color((500, 30), BLUE)
    expect(vm.run("see pasted.txt"), "xwrt copied")


def tones(path):
    """The tones in a recording, as (frequency, seconds)."""
    with wave.open(path) as f:
        rate, channels = f.getframerate(), f.getnchannels()
        samples = array.array("h", f.readframes(f.getnframes()))[::channels]
    found = []
    block = rate // 50
    for at in range(0, len(samples) - block, block):
        part = samples[at:at + block]
        crossings = [i for i in range(1, block) if part[i - 1] < 0 <= part[i]]
        frequency = 0
        if max(part) > 1000 and len(crossings) > 1:
            frequency = (len(crossings) - 1) * rate / (crossings[-1] - crossings[0])
        if found and abs(found[-1][0] - frequency) < 15:
            found[-1][1] += 0.02
        else:
            found.append([frequency, 0.02])
    return [(round(f), round(s, 2)) for f, s in found if f and s > 0.05]


def make_wav(path, frequency, seconds, rate, channels, bits):
    with wave.open(path, "wb") as f:
        f.setnchannels(channels)
        f.setsampwidth(bits // 8)
        f.setframerate(rate)
        for i in range(int(rate * seconds)):
            high = i * frequency * 2 // rate % 2 == 0
            f.writeframes((b"\xc0" if high else b"\x40") * channels if bits == 8 else
                          struct.pack("<h", 9000 if high else -9000) * channels)


def test_sound(vm):
    boot(vm)
    expect(vm.output(), "Sound card (AC'97)")
    expect(vm.run("volume 100"), "Volume: 100%")
    vm.run("play")
    expect(vm.run("play low.wav"), "Playing low.wav (0:01)")
    vm.run("play high.wav")
    expect(vm.run("play a.txt"), "not found")
    expect(vm.run("play /bin/play"), "not a WAV file")
    time.sleep(0.5)
    test_power_off(vm)

    heard = tones(vm.sound)
    wanted = [(523, 0.15), (659, 0.15), (784, 0.15), (1047, 0.3), (784, 0.15), (1047, 0.45),
              (200, 1), (1000, 0.5)]
    assert len(heard) == len(wanted) and all(
        abs(f - g) < 15 and abs(s - r) < 0.08 for (f, s), (g, r) in zip(heard, wanted)), \
        "heard %s, not %s" % (heard, wanted)


def test_no_sound_card(vm):
    expect(vm.run("play"), "play: no sound card.")


def test_apps(vm):
    vm.run("laf")
    before = vm.run("memo")
    for name in ("Files", "Notepad", "Clock", "Snake"):
        vm.click(*BUTTONS[name])
        time.sleep(1)
    vm.click(400, 752)                              # back to the terminal
    text = vm.run("tasks")
    for name in ("files", "notepad", "clock", "snake"):
        expect(text, name)
    for _ in range(4):
        vm.key("alt-tab")
        vm.key("alt-f4")
        time.sleep(0.5)
    text = vm.run("tasks")
    assert text.count("[") == 2, "an app is still running:\n" + text
    assert vm.run("memo") == before, "memory was not given back"


def test_files_app(vm):
    """Open /bin/hello and a new folder with the keyboard and mouse."""
    vm.type("files /bin &\n")
    vm.wait_for("started.\n")
    time.sleep(1)
    names = sorted(os.listdir(vm.programs))
    for _ in range(names.index("hello")):
        vm.key("down")
    vm.key("ret")
    expect(vm.wait_for("Hello from program.*(.|\n)*" + re.escape(PROMPT)), "/bin/hello")
    vm.type("exit\n")
    time.sleep(1)
    vm.key("backspace")                             # up, to /
    # "New folder". Each window opens a bit further down and to the right than the
    # last one, but this is the seventh, so it starts at the top again.
    vm.click(142, 66)
    vm.type("made here\n")
    time.sleep(0.5)
    vm.key("alt-f4")
    vm.type("\n")
    vm.wait_for("files finished")
    vm.type("goto /\nlaf\n")
    vm.wait_for("made here +<DIR>")
    vm.type("goto /root\n")
    vm.wait_for("minios:/root> $")


def test_crashing_window(vm):
    text = vm.run("crash window")
    expect(text, "The kernel refused all bad windows.")
    expect(text, "crash crashed: Page Fault")
    time.sleep(0.2)
    assert vm.colors((500, 30)) == [BLUE], "the window of the crashed program is left"


def test_text_mode(vm):
    boot(vm)
    expect(vm.run("clock"), "runs in text mode")
    vm.type("exit\n")
    vm.wait_for("Starting a new shell.")
    vm.wait_for(re.escape(PROMPT))
    expect(vm.run("calc 1 + 1"), "Result: 2")


def test_little_ram(vm):
    boot(vm)
    expect(vm.run("hello"), "Hello from program 2!")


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
DESKTOP_TESTS = [test_windows, test_apps, test_files_app, test_crashing_window,
                 test_power_off]
RESIZE_TESTS = [test_resize, test_power_off]
COPY_TESTS = [test_copy_and_paste, test_power_off]
TEXT_TESTS = [test_text_mode, test_files, test_power_off]
LITTLE_RAM_TESTS = [test_little_ram, test_files, test_power_off]
NO_DISK_TESTS = [test_boot_without_disk, test_no_sound_card, test_files, test_calc,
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
    kernel = sys.argv[4] if len(sys.argv) > 4 else "build/kernel.elf"
    MiniOS.programs = programs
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

        def desktop():
            disk = new_disk(workdir, "desktop.img", programs)
            return machine("desktop", DESKTOP_TESTS, disk=disk)

        def resize():
            disk = new_disk(workdir, "resize.img", programs)
            return machine("resize", RESIZE_TESTS, disk=disk)

        def copy():
            disk = new_disk(workdir, "copy.img", programs)
            return machine("copy", COPY_TESTS, disk=disk)

        def sound():
            disk = new_disk(workdir, "sound.img", programs)
            linux("mmd", "-i", disk, "::/root")
            for name, *format in (("low.wav", 200, 1, 11025, 1, 8),
                                  ("high.wav", 1000, 0.5, 44100, 2, 16)):
                path = os.path.join(workdir, name)
                make_wav(path, *format)
                linux("mcopy", "-i", disk, path, "::/root/" + name)
            return machine("sound", [test_sound], disk=disk,
                           sound=os.path.join(workdir, "sound.wav"))

        def text_mode():
            return machine("text", TEXT_TESTS, kernel=kernel)

        def little_ram():
            return machine("little-ram", LITTLE_RAM_TESTS, ram="8M")

        groups = [desktop, resize, copy, sound, files, ram, run_programs, tasks,
                  no_disk, text_mode, little_ram]
        with concurrent.futures.ThreadPoolExecutor(len(groups)) as pool:
            passed = all(list(pool.map(lambda group: group(), groups)))
    print("All tests passed." if passed else "Some tests FAILED.")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
