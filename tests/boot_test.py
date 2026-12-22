#!/usr/bin/env python3
"""Boot the MiniOS ISO in QEMU, type commands and check the replies.

Usage: python3 tests/boot_test.py [iso] [qemu-binary] [program-directory] [kernel]

Keys and mouse movements are sent through the QEMU monitor. Output is read
from the serial port, where MiniOS mirrors everything it prints; what windows
look like is checked on screenshots. Several machines run side by side, with
and without a disk. One starts [kernel] without GRUB and so in text mode.
"""

import array
import base64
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
import zlib

BOOT_TIMEOUT = 60
REPLY_TIMEOUT = 20
PROMPT = "minios:/root> "
TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools")
MAKE_DISK = os.path.join(TOOLS, "make_disk.sh")
INSTALL = os.path.join(TOOLS, "install_programs.sh")
CRASHES = ["null", "kernel", "code", "port", "divide", "fpu", "stack"]
BLUE, GREY, RED = (0x2F, 0x6F, 0xDE), (0x5A, 0x64, 0x72), (0xD6, 0x45, 0x41)
START = (34, 752)                                # the taskbar
FIRST_WINDOW = (372, 752)
START_MENU = ["Terminal", "Files", "Notepad", "Paint", "Pictures", "Calculator", "Clock",
              "Snake", "Settings", "Search files", "Trash", "Restart", "Power off"]

# 64 x 48 pixels, red on the left and blue on the right
NORMAL_JPEG = base64.b64decode(
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwz"
    "Oko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//2wBDAQ4ODhMREyYVFSZPNS01T09PT09PT09PT09P"
    "T09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT0//wAARCAAwAEADASIAAhEBAxEB/8QA"
    "FgABAQEAAAAAAAAAAAAAAAAAAAQF/8QAFBABAAAAAAAAAAAAAAAAAAAAAP/EABcBAQEBAQAAAAAAAAAA"
    "AAAAAAAHBQb/xAAUEQEAAAAAAAAAAAAAAAAAAAAA/9oADAMBAAIRAxEAPwDJAZbtAAEAChJ4AAvAT1Qw"
    "AEAChJ4AAvAT1QwAEAChJ4AA/9k=")
PROGRESSIVE_JPEG = base64.b64decode(
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwz"
    "Oko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//2wBDAQ4ODhMREyYVFSZPNS01T09PT09PT09PT09P"
    "T09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT0//wgARCAAwAEADASIAAhEBAxEB/8QA"
    "FQABAQAAAAAAAAAAAAAAAAAAAAT/xAAXAQEBAQEAAAAAAAAAAAAAAAAABgQF/9oADAMBAAIQAxAAAAGQ"
    "Ze0BOKGdAoE9RATihnQKBPUQE4oZ0D//xAAUEAEAAAAAAAAAAAAAAAAAAABQ/9oACAEBAAEFAkP/xAAU"
    "EQEAAAAAAAAAAAAAAAAAAAAw/9oACAEDAQE/AU//xAAUEQEAAAAAAAAAAAAAAAAAAAAw/9oACAECAQE/"
    "AU//xAAUEAEAAAAAAAAAAAAAAAAAAABQ/9oACAEBAAY/AkP/xAAUEAEAAAAAAAAAAAAAAAAAAABQ/9oA"
    "CAEBAAE/IUP/2gAMAwEAAgADAAAAEAAPfQAPfQAPff/EABQRAQAAAAAAAAAAAAAAAAAAADD/2gAIAQMB"
    "AT8QT//EABQRAQAAAAAAAAAAAAAAAAAAADD/2gAIAQIBAT8QT//EABQQAQAAAAAAAAAAAAAAAAAAAFD/"
    "2gAIAQEAAT8QQ//Z")

BIG_TEXT = "".join("line %d of a big file\n" % i for i in range(1, 12001))

KEYS = {
    " ": "spc", ".": "dot", ",": "comma", "/": "slash", "-": "minus",
    "+": "shift-equal", "*": "shift-8", "_": "shift-minus", "\n": "ret", "&": "shift-7",
    "=": "equal", "%": "shift-5", "<": "shift-comma", ">": "shift-dot",
}


class MiniOS:
    def __init__(self, iso, qemu, workdir, ram="32M", disk=None, kernel=None, disk_speed=None,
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
          + (["-drive", "file=%s,format=raw,if=ide,index=0%s" % (
                 disk, ",bps=%d" % disk_speed if disk_speed else "")] if disk else [])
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

    def choose_start(self, index, count=len(START_MENU)):
        """Click an item of the menu above the Start button."""
        self.click(60, 736 - 4 - 22 * (count - index) + 11)

    def open_app(self, name):
        self.click(*START)
        self.choose_start(START_MENU.index(name))

    def right_click(self, x, y):
        self.move(x, y)
        self.command("mouse_button 2")
        self.command("mouse_button 0")

    def click_with(self, key, x, y):
        """Click while a key is held. QEMU also waits that long after the key
        before it sends the next one."""
        self.move(x, y)
        self.command("sendkey %s 600" % key)
        self.command("mouse_button 1")
        self.command("mouse_button 0")
        time.sleep(1.4)

    def copy_with_ctrl(self, start, end):
        """Drag, and hold Ctrl while the button is released."""
        self.move(*start)
        self.command("mouse_button 1")
        self.move(*end)
        self.command("sendkey ctrl 600")
        time.sleep(0.2)
        self.command("mouse_button 0")
        time.sleep(1.4)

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


def test_moving(vm):
    """Copy, rename and move a whole directory. Its files must stay complete."""
    expect(vm.run("cpy d first"), "Copied: /root/d -> /root/first")
    vm.run("cpy /bin/hello first/hello")
    vm.run("cpy first copy")
    expect(vm.run("rename first Other_Name"), "Renamed")
    expect(vm.run("rename Other_Name copy"), "already exists")
    expect(vm.run("mov copy Other_Name"), "Moved")
    expect(vm.run("mov Other_Name Other_Name/copy"), "cannot be put into itself")
    expect(vm.run("cpy Other_Name Other_Name/x"), "cannot be put into itself")
    expect(vm.run("mov /bin Other_Name"), "system directory")
    expect(vm.run("mov /root/Other_Name /"), "Moved")
    vm.type("goto /Other_Name/copy/..\ngoto /root\n")
    vm.wait_for("minios:/root> $")
    expect(vm.run("run /Other_Name/copy/hello again"), "Hello again from program")
    expect(vm.run("look first"), "Not found")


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


def test_date(vm, minutes=0, zone="UTC"):
    text = vm.run("date")
    expect(text, zone + "\n")
    match = re.search(r"\d{4}-\d\d-\d\d \d\d:\d\d:\d\d", text)
    assert match, "no date in:\n" + text
    shown = datetime.datetime.strptime(match.group(), "%Y-%m-%d %H:%M:%S")
    now = datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None)
    now += datetime.timedelta(minutes=minutes)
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
    text = vm.run("spin &")
    expect(text, "[2] spin started")
    if "Spinning" not in text:                      # it may be faster than the shell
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
    vm.open_app("Terminal")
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


def test_quick_drag(vm):
    """Press, move and release before the desktop gets to handle it."""
    vm.wait_for_color((500, 30), BLUE)
    vm.move(300, 36)
    vm.monitor.sendall(b"mouse_button 1\n" + b"mouse_move 0 40\n" * 8 + b"mouse_button 0\n")
    vm.mouse = (300, 36 + 8 * 40)
    vm.wait_for_color((500, 30), vm.colors((1000, 30))[0])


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

    vm.click(*FIRST_WINDOW)                              # its button in the taskbar
    vm.wait_for_color((500, 30), vm.colors((20, 30))[0])
    vm.click(*FIRST_WINDOW)
    vm.wait_for_color((500, 30), BLUE)
    vm.click(662, 36)                               # its own button
    vm.wait_for_color((500, 30), vm.colors((20, 30))[0])

    vm.open_app("Clock")
    vm.wait_for_color((200, 60), BLUE)
    face = (0xF4, 0xF1, 0xEA)
    vm.wait_for_color((195, 104), face)
    vm.click(290, 328, to=(690, 728))               # the bottom right corner
    vm.wait_for_color((432, 133), face)
    vm.key("alt-f4")
    vm.wait_for_color((432, 133), vm.colors((20, 133))[0])
    vm.click(*FIRST_WINDOW)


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

    vm.open_app("Notepad")                   # its content starts at 68, 76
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


def test_settings(vm):
    """The window starts at (68, 76)."""
    boot(vm)
    vm.open_app("Settings")
    vm.wait_for_color((300, 60), BLUE)
    vm.click(512, 194)                              # time zone: one step ahead
    vm.click(68 + 40, 76 + 280)                     # the first window colour
    for _ in range(3):
        vm.key("right")                             # to the 4th
    vm.wait_for_color((300, 60), (0xB8, 0x62, 0x1B))
    vm.click(68 + 40 + 7 * 52, 76 + 200)            # black desktop
    vm.wait_for_color((900, 300), (0, 0, 0))
    vm.key("alt-f4")
    test_date(vm, 60, "UTC+1")
    expect(vm.run("see /settings.txt"),
           "volume 70\ntimezone 60\nbackground 000000 000000\nwindows B8621B\n")


def test_settings_are_kept(vm):
    boot(vm)
    vm.wait_for_color((500, 30), (0xB8, 0x62, 0x1B))
    vm.wait_for_color((900, 300), (0, 0, 0))
    test_date(vm, 60, "UTC+1")
    vm.type("write /settings.txt\ntimezone 9999\n")    # nonsense is left out
    vm.wait_for("bytes")


def test_bad_settings(vm):
    boot(vm)
    vm.wait_for_color((500, 30), BLUE)
    test_date(vm)


def make_png(path, left, right):
    """64 x 48 pixels in two colours."""
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data +
                struct.pack(">I", zlib.crc32(kind + data)))
    rows = (b"\0" + bytes(left) * 32 + bytes(right) * 32) * 48
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" +
                chunk(b"IHDR", struct.pack(">IIBBBBB", 64, 48, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def test_pictures(vm):
    """The window starts at (68, 76), the middle of the picture is at (388, 321)."""
    def wait_for_picture(left, right):
        for point, wanted in ((376, 321), left), ((400, 321), right):
            deadline = time.time() + REPLY_TIMEOUT
            while True:
                color = vm.colors(point)[0]
                if all(abs(a - b) < 12 for a, b in zip(color, wanted)):
                    break
                assert time.time() < deadline, "%s at %s, not %s" % (color, point, wanted)

    red, blue = (220, 40, 30), (30, 60, 210)
    boot(vm)
    vm.type("pictures one.png &\n")
    vm.wait_for("started")
    wait_for_picture((10, 200, 30), (250, 240, 20))
    vm.key("right")                                 # broken.jpg is before one.png
    wait_for_picture(red, blue)                     # three.jpg
    vm.key("right")
    vm.key("r")                                     # two.jpeg, red on top now
    vm.wait_for_color((388, 270), (0x15, 0x19, 0x1F))
    time.sleep(1)
    top, bottom = vm.colors((388, 305), (388, 337))
    assert top[0] > 200 and bottom[2] > 190, "not turned: %s, %s" % (top, bottom)
    vm.key("right")
    time.sleep(1)                                   # the broken one: only a message
    assert vm.colors((388, 200), (388, 300)) == [(0x15, 0x19, 0x1F)] * 2
    vm.key("alt-f4")
    vm.wait_for_color((500, 30), BLUE)
    expect(vm.run("pictures nothing.png"), "not found")


def test_wallpaper(vm):
    """Left of the first window and right of it are different halves."""
    vm.type("wallpaper one.png\n")
    vm.wait_for_color((15, 400), (10, 200, 30))
    vm.wait_for_color((900, 400), (250, 240, 20))
    vm.type("wallpaper broken.jpg\n")
    vm.wait_for("This picture is damaged")


def test_wallpaper_is_kept(vm):
    boot(vm)
    vm.wait_for_color((15, 400), (10, 200, 30))
    vm.run("wallpaper off")
    vm.wait_for_color((15, 767 - 40), (0x3D, 0x67, 0x79))
    expect(vm.run("see /wallpaper.bmp"), "not found")


def test_paint(vm):
    """The window starts at (68, 76), the picture at (162, 114)."""
    boot(vm)
    vm.open_app("Paint")
    vm.wait_for_color((500, 300), (255, 255, 255))
    vm.key("b")                                     # a box around (300, 250)
    vm.click(250, 200, to=(350, 300))
    vm.wait_for_color((250, 250), (0, 0, 0))
    vm.key("f")
    vm.click(68 + 6 + 28, 76 + 32 + 256 + 28)       # red
    vm.click(300, 250)
    vm.wait_for_color((280, 230), (0xE0, 0x31, 0x31))
    vm.wait_for_color((500, 300), (255, 255, 255))
    vm.key("ctrl-z")
    vm.wait_for_color((280, 230), (255, 255, 255))
    vm.key("ctrl-y")
    vm.wait_for_color((280, 230), (0xE0, 0x31, 0x31))
    vm.key("alt-f4")                                # save the changes? yes
    vm.type("yart\n")
    vm.wait_for_color((500, 30), BLUE)              # only the terminal is left
    expect(vm.run("laf"), "art.bmp")


def test_apps(vm):
    vm.run("laf")
    before = vm.run("memo")
    for name in ("Files", "Notepad", "Clock", "Snake", "Paint", "Settings", "Calculator"):
        vm.open_app(name)
        time.sleep(1)
    vm.click(*FIRST_WINDOW)                              # back to the terminal
    text = vm.run("tasks")
    for name in ("files", "notepad", "clock", "snake", "paint", "settings", "calculator"):
        expect(text, name)
    for _ in range(7):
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
    # last one, but the seventh starts at the top again. This is the tenth.
    vm.click(226, 150)
    vm.type("made here\n")
    time.sleep(0.5)
    for name in ("ctrl-c", "ctrl-v", "f2"):         # a copy, "made here 2", with a new name
        vm.key(name)
        time.sleep(0.3)
    vm.key("backspace")
    vm.type("too\n")
    time.sleep(0.3)
    vm.key("ctrl-x")                                # moved into the first one
    vm.key("up")
    vm.key("ret")
    time.sleep(0.3)
    vm.key("ctrl-v")
    time.sleep(0.3)
    vm.key("alt-f4")
    vm.type("\n")
    vm.wait_for("files finished")
    vm.type("goto /\nlaf\n")
    vm.wait_for("made here +<DIR>")
    vm.type("goto made here\nlaf\n")
    vm.wait_for("made here too +<DIR>")
    vm.type("goto /root\n")
    vm.wait_for("minios:/root> $")


def test_trash(vm):
    """Delete a full folder in Files, bring it back and delete it for good."""
    long_name = "x" * 54 + ".txt"                  # fits in /t, but not in /trash
    for command in ("mkd /t", "mkd /t/full", "mkd /t/full/deep", "new /t/" + long_name,
                    "cpy /bin/hello /t/full/deep/hello"):
        vm.run(command)
    opened = 0

    def in_files(directory, *actions):
        nonlocal opened
        x, y = 68 + 28 * opened, 76 + 28 * opened   # of the content
        opened += 1
        vm.type("files %s &\n" % directory)
        vm.wait_for_color((x + 300, y - 12), BLUE)
        time.sleep(0.3)
        for action in actions:
            if isinstance(action, int):
                vm.click(x + action, y + 16)        # a button
            else:
                vm.key(action)
            time.sleep(0.3)
        vm.key("alt-f4")
        vm.wait_for_color((300, 36), BLUE)
        vm.type("\n")
        vm.wait_for("files finished")
        vm.type("goto /t\ndtree\ngoto /root\n")
        text = vm.wait_for("Moved to: /root\n")
        vm.wait_for(re.escape(PROMPT) + "$")
        return text

    assert "full" not in in_files("/t", "delete")
    expect(vm.run("see /trash/.places"), "full/t/full\n")
    vm.run("mkd /t/full")                           # its old name is taken now
    text = in_files("/trash", 60)                   # "Restore"
    assert re.search(r"full/\n.* full 2/\n.* deep/\n.* hello\n", text), text

    text = in_files("/t", "down", "delete", "delete", "n")    # the long name needs a yes
    assert "full 2" not in text and long_name in text, text
    # /bin cannot be deleted. Then "Trash" and "Empty trash".
    text = in_files("/t", "down", "delete", "y", "backspace", *["up"] * 4, "delete", "y",
                    550, 370, "y")
    assert "full/" in text and long_name not in text, text
    expect(vm.run("see /trash/.places"), "not found")
    vm.run("run /bin/hello")
    assert "full 2" not in vm.run("laf")


def test_selection(vm):
    """Several files at once in Files: copy, move and delete."""
    for command in ["mkd /s", "mkd /s/box"] + ["new /s/%s.txt" % name for name in "abcdef"]:
        vm.run(command)
    x, y = 68, 76                                   # of the content
    vm.type("files /s &\n")
    vm.wait_for_color((x + 300, y - 12), BLUE)
    time.sleep(0.3)

    def row(index):
        return x + 250, y + 90 + 20 * index         # the directory "box" is row 0

    def keys(*names):
        for name in names:
            vm.key(name)
            time.sleep(0.3)

    # a to c with Shift, without b, into the box
    vm.click(*row(1))
    keys("shift-down", "shift-down")
    vm.click_with("ctrl", *row(2))
    vm.wait_for_color((x + 460, row(2)[1]), (0xF5, 0xF6, 0xF8))
    vm.wait_for_color((x + 460, row(3)[1]), BLUE)
    keys("ctrl-x")
    vm.click(*row(0))
    keys("ret", "ctrl-v")
    # Copy both again, right here
    keys("ctrl-c", "ctrl-v", "backspace")
    # d to f go to the trash
    vm.click(*row(2))
    vm.click_with("shift", *row(4))
    keys("delete", "alt-f4")
    vm.type("\n")
    vm.wait_for("files finished")
    vm.type("goto /s\ndtree\ngoto /root\n")
    text = vm.wait_for("Moved to: /root\n")
    vm.wait_for(re.escape(PROMPT) + "$")
    names = re.findall(r"[\w ]+\.txt", text)
    assert [n.strip() for n in names] == ["b.txt", "a 2.txt", "a.txt", "c 2.txt", "c.txt"], text
    text = vm.run("see /trash/.places")
    for name in "def":
        expect(text, "%s.txt/s/%s.txt\n" % (name, name))


def test_search(vm):
    """In the terminal, then in Files, where a result is opened."""
    text = vm.run("find A.TXT")
    expect(text, "Nothing found")
    vm.type("goto /\nfind A.TXT\ngoto /root\n")
    text = vm.wait_for("Moved to: /root\n")
    vm.wait_for(re.escape(PROMPT) + "$")
    expect(text, "  /s/box/a.txt\n")
    assert "/trash" not in text, text

    vm.run("mkd /s/box/deepest")
    vm.type("files -search &\n")                    # the second window
    vm.wait_for_color((68 + 28 + 300, 76 + 28 - 12), BLUE)
    time.sleep(0.3)
    vm.type("DEEP\n")
    time.sleep(0.5)
    vm.key("ret")                                   # opens the directory
    time.sleep(0.3)
    vm.click(68 + 28 + 100, 76 + 28 + 16)           # "New folder"
    vm.type("found\n")
    time.sleep(0.3)
    vm.key("alt-f4")
    vm.type("\n")
    vm.wait_for("files finished")
    vm.type("goto /s/box/deepest/found\ngoto /root\n")
    vm.wait_for("Moved to: /s/box/deepest/found\n")
    vm.wait_for("minios:/root> $")


def test_right_click(vm):
    """Open Files from the menu of the desktop, and use the one in Files."""
    vm.right_click(800, 500)
    vm.click(830, 536)                              # "Files", the third window
    x, y = 68 + 56, 76 + 56
    vm.wait_for_color((x + 300, y - 12), BLUE)
    time.sleep(0.3)
    vm.right_click(x + 200, y + 222)                # on nothing
    vm.click(x + 220, y + 222 + 4 + 22 + 11)        # "New folder"
    vm.type("clicked\n")
    time.sleep(0.3)
    vm.right_click(x + 200, y + 110)                # on /clicked, after /bin
    vm.click(x + 220, y + 110 + 4 + 4 * 22 + 11)     # "Delete"
    time.sleep(0.5)
    vm.key("alt-f4")
    vm.wait_for_color((300, 36), BLUE)
    vm.type("\n")
    expect(vm.run("see /trash/.places"), "clicked/clicked\n")
    # A click next to the menu only closes it
    vm.right_click(800, 500)
    vm.wait_for_color((805, 590), (0xFB, 0xFB, 0xFC))
    vm.click(300, 600)
    vm.wait_for_color((805, 590), vm.colors((700, 590))[0])


def test_dragging(vm):
    """In Files: into a directory, a level up, to the trash, and not at all."""
    for command in ["mkd /d", "mkd /d/box"] + ["new /d/%s.txt" % name for name in "abcdef"]:
        vm.run(command)
    x, y = 68, 76
    vm.type("files /d &\n")
    vm.wait_for_color((x + 300, y - 12), BLUE)
    time.sleep(0.3)

    def row(index):
        return x + 250, y + 90 + 20 * index         # the directory "box" is row 0

    def drag(start, end):
        vm.click(*start, to=end)
        time.sleep(0.5)

    # a and b together into the box, c and d after each other to other places
    vm.click(*row(1))
    vm.key("shift-down")
    time.sleep(0.3)
    drag(row(2), row(0))
    drag(row(1), (x + 28, y + 17))                  # "Up"
    drag(row(1), (x + 565, y + 17))                 # "Trash"
    drag(row(1), row(2))                            # onto a file: nothing happens
    drag(row(0), row(0))
    # Escape stops it
    vm.move(*row(2))
    vm.command("mouse_button 1")
    vm.move(*row(0))
    vm.key("esc")
    time.sleep(0.3)
    vm.command("mouse_button 0")
    time.sleep(0.3)
    vm.key("alt-f4")
    vm.type("\n")
    vm.wait_for("files finished")
    vm.type("goto /\nfind .txt\ngoto /root\n")
    text = vm.wait_for("Moved to: /root\n")
    vm.wait_for(re.escape(PROMPT) + "$")
    names = re.findall(r"  (/\S+\.txt)", text)
    assert sorted(n for n in names if "Big" not in n and n != "/history.txt") == [
        "/c.txt", "/d/box/a.txt", "/d/box/b.txt", "/d/e.txt", "/d/f.txt"], text
    expect(vm.run("see /trash/.places"), "d.txt/d/d.txt")


ICONS = {name: (976, 38 + 84 * i) for i, name in
         enumerate(("Files", "Terminal", "Notepad", "Paint", "Trash", "first", "second"))}


def test_icons(vm):
    """Apps and files on the desktop."""
    def window(open):                               # the third one opened next
        vm.wait_for_color((500, 36), GREY if open else BLUE)

    def double_click(name):
        vm.click(*ICONS[name])
        vm.click(*ICONS[name])

    def background():
        return vm.colors(ICONS["first"])[0]

    window(open=False)                              # the desktop is there
    empty = vm.colors((800, ICONS["first"][1]))[0]
    vm.wait_for_color(ICONS["first"], empty)
    vm.run("new /desktop/a note.txt")
    deadline = time.time() + 5
    while background() == empty:
        assert time.time() < deadline, "the new file has no icon"
        time.sleep(0.2)
    double_click("Notepad")
    window(open=True)
    time.sleep(0.4)
    vm.type("from an icon")
    vm.key("ctrl-a")
    vm.key("ctrl-c")
    vm.key("alt-f4")
    vm.type("n")
    window(open=False)
    # Write into the file, opened from its icon
    double_click("first")
    window(open=True)
    time.sleep(0.4)
    vm.key("ctrl-v")
    vm.key("ctrl-s")
    vm.key("alt-f4")
    window(open=False)
    expect(vm.run("see /desktop/a note.txt"), "from an icon")
    # "Show in folder" selects the file; send it to the trash there
    vm.right_click(*ICONS["first"])
    vm.click(ICONS["first"][0] + 10, ICONS["first"][1] + 4 + 22 + 11)
    window(open=True)
    time.sleep(0.5)
    vm.key("delete")
    time.sleep(0.5)
    vm.key("alt-f4")
    window(open=False)
    vm.wait_for_color(ICONS["first"], empty)
    expect(vm.run("see /trash/.places"), "a note.txt/desktop/a note.txt")
    expect(vm.run("deld /desktop"), "system directory")
    expect(vm.run("mov /desktop /bin"), "Error")


def test_start_menu(vm):
    """With the mouse and the Windows key; cancel, then power off."""
    white = (0xFB, 0xFB, 0xFC)
    point = (128, 470)                              # behind it is the desktop
    empty = vm.colors(point)[0]
    vm.click(*START)
    vm.wait_for_color(point, white)
    vm.click(*START)
    vm.wait_for_color(point, empty)
    vm.key("meta_l")
    vm.wait_for_color(point, white)
    for key in ("up", "ret"):                       # "Power off"
        vm.key(key)
        time.sleep(0.3)
    vm.wait_for_color(point, empty)                 # now there is a small menu
    vm.choose_start(1, 2)                           # "Cancel"
    time.sleep(0.3)
    expect(vm.run("wrt still here"), "still here")
    vm.key("meta_l")
    for _ in range(9):
        vm.key("down")
    vm.key("ret")                                   # "Settings"
    vm.wait_for_color((500, 36), GREY)
    time.sleep(0.3)
    vm.key("alt-f4")
    vm.wait_for_color((500, 36), BLUE)


def test_power_off_in_menu(vm):
    vm.open_app("Power off")
    time.sleep(0.3)
    vm.key("down")
    vm.key("ret")                                   # "Power off now"
    vm.process.wait(timeout=REPLY_TIMEOUT)
    assert vm.process.returncode == 0


def cell(column, row):
    """The middle of an icon; column 0 is on the right."""
    return 976 - 96 * column, 38 + 84 * row


def test_icon_places(vm):
    """Move icons, rename and delete a file. The places are kept."""
    column = cell(3, 6)[0]
    vm.wait_for_color((500, 36), BLUE)               # the desktop is there
    empty = {row: vm.colors(cell(3, row))[0] for row in (5, 6, 7)}
    vm.click(*cell(0, 3), to=cell(3, 7))            # Paint
    vm.click(*cell(3, 7), to=cell(3, 6))            # at once: this is no double click
    vm.wait_for_color((column + 8, cell(3, 6)[1] - 8), (0x2F, 0x6F, 0xDE))
    vm.wait_for_color((500, 36), GREY)              # the user works on the desktop
    vm.run("new /desktop/one.txt")                  # goes to the gap that Paint left
    assert vm.colors((500, 36))[0] == BLUE          # typing brings the terminal back
    time.sleep(1)
    vm.right_click(*cell(0, 3))
    vm.click(cell(0, 3)[0], cell(0, 3)[1] + 4 + 2 * 22 + 11)     # "Rename"
    for _ in range(7):
        vm.key("backspace")
    vm.type("a  b.txt\n")
    time.sleep(1)
    vm.click(*cell(0, 3), to=cell(3, 5))            # it is still there
    vm.wait_for_color((column - 8, cell(3, 5)[1] - 10), (0xFB, 0xFB, 0xF8))
    vm.run("mkd /desktop/box")
    time.sleep(1)
    vm.click(*cell(0, 3), to=cell(3, 7))
    vm.wait_for_color((column - 10, cell(3, 7)[1]), (0xE5, 0xA9, 0x3B))
    expect(vm.run("see /icons.txt"), "3 7 /desktop/box")
    expect(vm.run("see /icons.txt"), "3 5 /desktop/a  b.txt")
    expect(vm.run("see /icons.txt"), "3 6 Paint")
    # The file onto the directory, and the directory into the trash
    vm.click(*cell(3, 5), to=cell(3, 7))
    vm.wait_for_color(cell(3, 5), empty[5])
    expect(vm.run("look /desktop/box/a  b.txt"), "a  b.txt")
    vm.right_click(*cell(3, 7))
    vm.click(cell(3, 7)[0] + 20, cell(3, 7)[1] + 4 + 3 * 22 + 11)    # "Delete"
    vm.wait_for_color(cell(3, 7), empty[7])
    expect(vm.run("see /trash/.places"), "box/desktop/box")


def test_icon_places_are_kept(vm):
    boot(vm)
    vm.wait_for_color((cell(3, 6)[0] + 8, cell(3, 6)[1] - 8), (0x2F, 0x6F, 0xDE))
    vm.right_click(500, 600)
    vm.click(530, 736 - 4 - 11)                     # "Arrange icons", the last one
    vm.wait_for_color((cell(0, 3)[0] + 8, cell(0, 3)[1] - 8), (0x2F, 0x6F, 0xDE))
    expect(vm.run("see /icons.txt"), "not found")


def open_two_folders(vm):
    """/from below /to. The first file of /from is at (300, 566)."""
    vm.type("files /from &\n")
    vm.wait_for_color((500, 36), GREY)
    time.sleep(0.5)
    vm.click(400, 64, to=(400, 464))                # its content is at 68, 476 now
    vm.click(500, 36)
    vm.type("files /to &\n")
    time.sleep(1)                                   # at 96, 104
    vm.click(400, 92, to=(400, 34))                 # at 96, 46
    time.sleep(0.5)


def test_drag_between_windows(vm):
    """From one Files window to another, to the desktop and back."""
    for command in ("mkd /from", "mkd /to", "new /from/a.txt", "new /from/b.txt", "new /from/c.txt"):
        vm.run(command)
    open_two_folders(vm)

    def drag(start, end):
        vm.click(*start, to=end)
        time.sleep(0.8)

    def row(index):                                 # in /from
        return 300, 476 + 90 + 20 * index

    drag(row(0), (300, 300))                        # a.txt
    vm.move(*row(0))
    vm.command("mouse_button 1")                    # b.txt: slowly, but not dropped
    vm.move(300, 300)
    time.sleep(0.4)
    vm.key("esc")
    time.sleep(0.3)
    vm.command("mouse_button 0")
    time.sleep(0.3)
    drag(row(0), cell(1, 4))                        # b.txt to the desktop
    vm.wait_for_color((cell(1, 4)[0] - 8, cell(1, 4)[1] - 10), (0xFB, 0xFB, 0xF8))
    drag(row(0), cell(0, 4))                        # c.txt into the trash
    drag(cell(1, 4), (300, 300))                    # b.txt from there to the other window
    for _ in range(2):
        vm.key("alt-f4")
        time.sleep(0.4)
    vm.type("\ngoto /to\nlaf\ngoto /root\n")
    text = vm.wait_for("Moved to: /root\n")
    vm.wait_for(re.escape(PROMPT) + "$")
    assert re.findall(r"(\w+\.txt)", text) == ["a.txt", "b.txt"], text
    expect(vm.run("see /trash/.places"), "c.txt/from/c.txt")


def test_copy_and_replace(vm):
    """Hold Ctrl to copy. If a name is taken, skip or replace."""
    for command in ("mkd /from", "mkd /to", "new /from/a.txt", "new /to/a.txt",
                    "write /from/a.txt\nnew text", "write /to/a.txt\nold text"):
        vm.type(command + "\n")
        time.sleep(0.4)
    open_two_folders(vm)
    file, window, desktop = (300, 566), (300, 300), cell(1, 4)
    paper = (desktop[0] - 8, desktop[1] - 10)
    empty = vm.colors(paper)[0]

    vm.copy_with_ctrl(file, desktop)
    vm.wait_for_color(paper, (0xFB, 0xFB, 0xF8))
    for key in ("n", "y"):                          # Files asks: first skip, then replace
        vm.click(*desktop, to=window)
        time.sleep(0.8)
        vm.wait_for_color(paper, (0xFB, 0xFB, 0xF8))
        vm.key(key)
        time.sleep(0.8)
    vm.wait_for_color(paper, empty)
    vm.copy_with_ctrl(file, desktop)
    vm.copy_with_ctrl(file, desktop)                # now the desktop asks in a window
    vm.key("ret")
    time.sleep(0.8)
    vm.copy_with_ctrl(file, (300, 690))             # in the same folder: gets a number
    for _ in range(2):
        vm.key("alt-f4")
        time.sleep(0.4)
    vm.type("\nls_done\n")
    vm.wait_for("ls_done")
    vm.wait_for(re.escape(PROMPT) + "$")
    for name in ("/to/a.txt", "/from/a.txt", "/from/a 2.txt", "/desktop/a.txt"):
        expect(vm.run("see " + name), "new text")
    places = vm.run("see /trash/.places")
    expect(places, "a.txt/to/a.txt")
    expect(places, "/desktop/a.txt")
    expect(vm.run("see /trash/a.txt"), "old text")


def test_several_icons(vm):
    """Select with a frame and with Ctrl; move and delete them together."""
    for name in ("one", "three", "two"):            # also their order on the desktop
        vm.run("new /desktop/%s.txt" % name)
    white = (0xFB, 0xFB, 0xF8)

    def paper(column, row):
        return cell(column, row)[0] - 8, cell(column, row)[1] - 10

    vm.wait_for_color(paper(0, 7), white)
    vm.wait_for_color((500, 36), BLUE)               # the desktop is there
    empty = {row: vm.colors(paper(3, row))[0] for row in (5, 6, 7)}
    vm.click(900, 440, to=(1010, 590))              # around the first two
    vm.click(*cell(0, 5), to=cell(3, 6))
    vm.wait_for_color(paper(3, 6), white)
    vm.wait_for_color(paper(3, 7), white)
    vm.wait_for_color(paper(0, 7), white)           # the third one stays
    vm.click_with("ctrl", *cell(0, 7))              # add it, and take one out
    vm.click_with("ctrl", *cell(3, 6))
    vm.click(*cell(0, 7), to=cell(0, 4))            # two of them into the trash
    vm.wait_for_color(paper(3, 7), empty[7])
    vm.wait_for_color(paper(3, 6), white)
    text = vm.run("see /trash/.places")
    assert sorted(re.findall(r"/desktop/(\w+)", text)) == ["three", "two"], text


def test_unsaved_work(vm):
    """Neither the menu nor `bye` may lose it without asking."""
    vm.open_app("Notepad")
    vm.wait_for_color((500, 36), GREY)
    time.sleep(0.5)
    vm.type("hello")
    vm.click(*FIRST_WINDOW)
    expect(vm.run("bye"), "unsaved work")
    expect(vm.run("rst"), "unsaved work")
    vm.wait_for_color((500, 36), BLUE)
    vm.open_app("Power off")
    time.sleep(0.3)
    vm.choose_start(0, 3)                           # "Show unsaved work"
    vm.wait_for_color((500, 36), GREY)
    vm.key("ctrl-z")                                # nothing to save any more
    time.sleep(0.3)
    vm.key("alt-f4")
    vm.wait_for_color((500, 36), BLUE)
    vm.type("edit x.txt\n")
    time.sleep(0.5)
    vm.type("y")
    vm.open_app("Terminal")
    time.sleep(1)
    vm.type("bye\n")
    vm.wait_for("unsaved work")
    vm.type("exit\n")
    vm.wait_for_color((500, 36), BLUE)
    vm.key("alt-f4")                                # the terminal with the editor, too
    vm.wait_for_color((680, 50), (0xFB, 0xFB, 0xFC))
    vm.key("esc")                                   # closes the menu
    time.sleep(0.3)
    vm.key("esc")                                   # saves and ends the editor
    vm.wait_for(re.escape(PROMPT) + "$")


def test_undo(vm):
    """Take back what was done in Files and on the desktop, the last thing first."""
    for command in ("mkd /from", "mkd /to", "new /from/a.txt", "new /from/b.txt",
                    "new /desktop/one.txt", "write /from/a.txt\nnew text"):
        vm.type(command + "\n")
        time.sleep(0.4)
    open_two_folders(vm)
    file = (300, 566)
    vm.click(*file, to=(300, 300))                  # move a.txt
    time.sleep(0.8)
    vm.copy_with_ctrl(file, (300, 300))             # copy b.txt
    vm.click(*file)
    vm.key("f2")                                    # rename b.txt
    for _ in range(5):
        vm.key("backspace")
    vm.type("c\n")
    time.sleep(0.4)
    vm.key("delete")
    time.sleep(0.6)
    icon = cell(0, 5)
    vm.right_click(*icon)
    vm.click(icon[0] + 20, icon[1] + 4 + 3 * 22 + 11)     # delete one.txt
    time.sleep(1.2)

    def undo():
        vm.key("ctrl-z")
        time.sleep(1)

    vm.click(800, 600)
    undo()                                          # one.txt is back
    vm.wait_for_color((icon[0] - 8, icon[1] - 10), (0xFB, 0xFB, 0xF8))
    vm.click(300, 700)                              # the others in Files
    undo()
    undo()
    vm.click(372, 752)
    expect(vm.run("look /from/b.txt"), "b.txt")
    vm.type("undo\n")                               # and in a terminal
    vm.wait_for("Undone: b.txt: copied to /to")
    vm.type("undo\n")
    vm.wait_for("Undone: a.txt: moved to /to")
    expect(vm.run("see /from/a.txt"), "new text")
    expect(vm.run("undo"), "Nothing to undo")

    # All of it again: move, copy, rename, delete, and the file from the desktop
    for wanted in ("a.txt: moved to /to", "b.txt: copied to /to", "b.txt: renamed to c",
                   "c: moved to the trash", "one.txt: moved to the trash"):
        expect(vm.run("redo"), "Redone: " + wanted)
    expect(vm.run("redo"), "Nothing to redo")
    expect(vm.run("see /to/a.txt"), "new text")
    expect(vm.run("look /to/b.txt"), "Found")
    expect(vm.run("look /from/c"), "Not found")
    text = vm.run("see /trash/.places")
    assert re.findall(r"/(from/\S+|desktop/\S+)", text) == ["from/c", "desktop/one.txt"], text
    vm.click(800, 600)
    undo()
    vm.wait_for_color((icon[0] - 8, icon[1] - 10), (0xFB, 0xFB, 0xF8))
    vm.key("ctrl-y")                                # on the desktop
    vm.wait_for_color((icon[0] - 8, icon[1] - 10), vm.colors((icon[0] - 60, icon[1] - 10))[0])
    undo()
    for name in ("ctrl-y", "ctrl-z") * 3:           # quickly: they must not overlap
        vm.key(name)
    time.sleep(2)
    vm.wait_for_color((icon[0] - 8, icon[1] - 10), (0xFB, 0xFB, 0xF8))
    vm.type("\n")
    vm.click(*icon, to=cell(0, 4))                  # a new change: nothing to redo now
    time.sleep(1)
    vm.type("\n")
    expect(vm.run("redo"), "Nothing to redo")


def test_sorting(vm):
    """Click the headings in Files; copy the first file each time to see the order."""
    for command in ("mkd /s", "mkd /s/box", "mkd /to", "bigfile /s/Middle.bin 30",
                    "bigfile /s/zebra.bin 90", "new /s/apple.txt"):
        vm.type(command + "\n")
        time.sleep(2.1)                             # the time is kept in steps of 2 seconds
    vm.type("files /s &\n")
    vm.wait_for_color((500, 36), GREY)
    time.sleep(0.5)
    name, date, size = (200, 146), (440, 146), (640, 146)
    order = []
    for clicks in ([], [name], [size], [size], [date], [date], [name]):
        for heading in clicks:
            vm.click(*heading)
            time.sleep(0.3)
        vm.click(300, 186)                          # the first one after the directory
        vm.key("ctrl-c")
        time.sleep(0.3)
        vm.click(300, 700)                          # into the terminal
        vm.click(372, 752)
        time.sleep(0.3)
        vm.type("wrt ")
        vm.key("ctrl-v")
        vm.type("\n")
        order.append(re.search(r"/s/(\w+)\.\w+\n(?!.*wrt)", vm.wait_for(r"wrt /s/\S+\n")).group(1))
        vm.click(498, 752)                          # back to Files
        time.sleep(0.3)
    assert order == ["apple", "zebra", "zebra", "apple", "apple", "Middle", "apple"], order
    vm.key("alt-f4")
    time.sleep(0.4)
    vm.type("\n")


def test_tab_key(vm):
    """Complete commands, programs and names, also with spaces and in the middle."""
    for command in ("mkd /t", "mkd /t/box", "new /t/box/deep.txt", "new /t/My long name.txt",
                    "new /t/My longer one.txt", "write /t/box/deep.txt\nfound it", "goto /t"):
        vm.type(command + "\n")
        time.sleep(0.4)
    vm.wait_for("Moved to: /t")

    def line(*parts):
        for part in parts:
            if part in ("tab", "left", "home"):
                vm.key(part)
                time.sleep(0.4)
            else:
                vm.type(part)

    line("osi", "tab", "\n")                        # a command
    vm.wait_for("Built by|Version|MiniOS v1.0")
    line("hel", "tab", "you\n")                     # a program
    vm.wait_for("Hello you from program")
    line("see b", "tab", "d", "tab", "\n")          # box/, then deep.txt
    vm.wait_for("found it")
    line("see /b", "tab", "\n")                      # not Big_Text_From_Linux.txt
    vm.wait_for("/bin.*is a directory")
    line("look MY", "tab", "tab")                   # "My long", then both names
    vm.wait_for(r"My long name.txt +My longer one.txt")
    line("er", "tab", "\n")
    vm.wait_for("Found: /t/My longer one.txt")
    line("see /t/box/de x", "left", "left", "tab", "home", "\n")
    vm.wait_for("deep.txt x")
    line("cpy box/deep.txt copy", "tab", ".txt\n")  # nothing fits: nothing happens
    time.sleep(0.4)
    line("goto ", "tab", "\n")                      # there is only one directory
    vm.wait_for("Moved to: /t/box")
    line("see ../cop", "tab", "\n")
    vm.wait_for("found it")
    vm.type("goto /root\n")
    vm.wait_for(re.escape(PROMPT) + "$")


def test_find(vm):
    """Find text in Notepad and type something else in its place."""
    boot(vm)
    vm.run("new /root/find.txt")
    vm.type("write /root/find.txt\nThe cat, the dog and THE end\n")
    time.sleep(0.4)
    vm.type("run notepad /root/find.txt &\n")
    vm.wait_for("started")
    time.sleep(0.7)

    def find(*keys):
        vm.key("ctrl-f")
        for key in keys:
            if len(key) > 3 or key in ("up", "ret", "esc"):
                vm.key(key)
            else:
                vm.type(key)
        vm.key("esc")
        time.sleep(0.2)

    find("the", "ret", "ret")                       # the third one
    vm.type("3")
    find("up")                                      # none is behind it: before it
    vm.type("2")
    find("backspace", "backspace", "backspace", "zzz")      # not found: nothing changes
    find("backspace", "backspace", "backspace", "the", "ret", "ret")    # around the end
    vm.type("1")
    vm.key("ctrl-s")
    vm.key("alt-f4")
    vm.wait_for_color((500, 30), BLUE)
    expect(vm.run("see /root/find.txt"), "1 cat, 2 dog and 3 end")


def test_replace(vm):
    """Replace text in Notepad, undo that and do it again."""
    vm.type("write /root/find.txt\nThe cat, the dog and THE end\n")
    time.sleep(0.4)
    vm.type("run notepad /root/find.txt &\n")
    vm.wait_for_color((500, 36), GREY)
    time.sleep(0.5)
    vm.key("ctrl-h")
    vm.type("the\n")
    vm.type("a\n")                                  # one
    vm.key("esc")
    vm.key("ctrl-z")
    vm.key("ctrl-y")
    vm.key("ctrl-h")
    vm.key("ret")
    for key in ("backspace", "x", "y", "ctrl-a"):   # the two others
        vm.key(key)
    vm.key("ctrl-z")                                # both at once
    vm.key("ctrl-z")
    for i in range(3):                              # there are only two
        vm.key("ctrl-y")
    time.sleep(0.3)
    vm.key("ctrl-s")
    vm.key("alt-f4")
    vm.wait_for_color((500, 30), BLUE)
    expect(vm.run("see /root/find.txt"), "a cat, xy dog and xy end")


def test_lines(vm):
    """The numbers next to the text, and "Go to line"."""
    vm.run("new lines.txt")
    vm.type("write lines.txt\nend\n")
    time.sleep(0.4)
    vm.type("run notepad lines.txt &\n")
    vm.wait_for_color((500, 36), GREY)
    left = (70, 300)
    vm.wait_for_color(left, (0xEF, 0xEF, 0xEA))
    for i in range(12):
        vm.key("ret")
    for line in ("g", "4"), ("g", "9", "9"), ("g", "1", "1"):
        vm.key("ctrl-" + line[0])
        vm.type("".join(line[1:]) + "x\n")         # letters are ignored
        vm.type("<%s>" % "".join(line[1:]))
    vm.key("ctrl-l")
    vm.wait_for_color(left, (0xFB, 0xFB, 0xF8))
    vm.key("ctrl-l")
    vm.wait_for_color(left, (0xEF, 0xEF, 0xEA))
    vm.key("ctrl-s")
    vm.key("alt-f4")
    vm.wait_for_color((500, 30), BLUE)
    expect(vm.run("see lines.txt"), "\n\n\n<4>" + "\n" * 7 + "<11>\n\n<99>end")


def test_word_wrap(vm):
    """Long lines in Notepad are divided between words."""
    vm.run("new wrap.txt")
    vm.type("run notepad wrap.txt &\n")
    vm.wait_for_color((500, 36), GREY)
    vm.type("seven77 " * 14)
    vm.key("ctrl-g")
    vm.type("1\n")
    vm.key("down")
    vm.type("a")                                    # at the start of the second row
    vm.key("end")
    vm.type("b")
    vm.key("up")
    vm.key("end")
    vm.type("c")                                    # the space stays behind it
    vm.key("ctrl-s")
    vm.key("alt-f4")
    vm.wait_for_color((500, 30), BLUE)
    text = vm.run("see wrap.txt")
    assert re.search(r"(seven77 ){7,8}seven77c aseven77 (seven77 )*b?", text), text
    expect(text, " b")


def test_search_history(vm):
    """Ctrl+R finds old commands by a part of them."""
    vm.run("wrt first apple")
    vm.run("wrt second apple")
    vm.type("wrt un")
    vm.key("ctrl-r")
    vm.type("APPLE")
    vm.key("ctrl-r")                                # the one before
    vm.type("\n")
    vm.wait_for("\nfirst apple")
    vm.type("wrt un")
    vm.key("ctrl-r")
    vm.type("appleq")                               # not found
    vm.key("esc")
    vm.type("changed\n")
    vm.wait_for("\nunchanged")
    vm.key("ctrl-r")
    vm.type("appleq")
    vm.key("backspace")                             # found again: the last one used
    vm.key("end")
    vm.type("s\n")
    vm.wait_for("\nfirst apples")


def test_screenshot(vm):
    """Print Screen saves the screen, with an open menu but without the pointer."""
    white = (0xFB, 0xFB, 0xFC)
    empty = vm.colors((990, 700))[0]
    vm.click(*START)
    vm.wait_for_color((100, 600), white)
    vm.move(100, 600)
    vm.key("print")
    vm.wait_for_color((990, 700), RED)             # "Saved as ..."
    vm.wait_for_color((100, 700), white)            # still open
    vm.key("esc")
    vm.wait_for_color((990, 700), empty)
    vm.key("alt-print")
    vm.wait_for_color((990, 700), RED)


def test_screenshot_on_linux(vm):
    """The same picture outside of MiniOS."""
    copy = vm.disk + ".bmp"
    linux("mcopy", "-i", vm.disk, "::/desktop/screenshot 2.bmp", copy)
    linux("mcopy", "-o", "-i", vm.disk, "::/desktop/screenshot.bmp", copy)
    with open(copy, "rb") as f:
        data = f.read()
    start, _, width, height = struct.unpack("<IIii", data[10:26])
    assert data[:2] == b"BM" and (width, height) == (1024, 768), data[:26]

    def color(x, y):
        at = start + (height - 1 - y) * width * 3 + x * 3
        return tuple(reversed(data[at:at + 3]))
    assert color(500, 30) == BLUE, color(500, 30)
    menu = [color(100 + i, 600 + 2 * i) for i in range(8)]      # the pointer was there
    assert (0xFF, 0xFF, 0xFF) not in menu and color(100, 700) == (0xFB, 0xFB, 0xFC), menu


def test_icon_properties(vm):
    """The window with the properties opens for one icon and for several."""
    paper = (0xFB, 0xFB, 0xFC)
    vm.run("mkd /desktop/box")
    vm.run("new /desktop/one.txt")
    vm.wait_for_color((cell(0, 6)[0] - 8, cell(0, 6)[1] - 10), (0xFB, 0xFB, 0xF8))
    x, y = cell(0, 5)
    vm.right_click(x, y)
    vm.click(x + 20, y + 4 + 4 * 22 + 11)           # "Properties", the last one
    vm.wait_for_color((620, 200), paper)
    vm.key("esc")
    vm.wait_for_color((500, 30), BLUE)
    vm.click(*cell(0, 6))
    vm.click_with("ctrl", x, y)
    vm.key("ctrl-i")
    vm.wait_for_color((500, 30), GREY)
    time.sleep(0.4)
    colors = vm.colors(*[(620, row) for row in range(80, 300, 10)])
    assert colors.count(paper) >= 8, colors         # it is almost 100 high
    vm.key("esc")
    vm.wait_for_color((500, 30), BLUE)
    expect(vm.run("info box"), "Usage")


def test_history_is_kept(vm):
    """A new shell knows the commands from before the restart."""
    boot(vm)
    expect(vm.run("history"), "] info box\n")
    for i in range(3):                              # over "history" and "bye"
        vm.key("up")
    vm.type("\n")
    vm.wait_for("Usage: info")
    expect(vm.run("history clear"), "cleared")
    text = vm.run("see /history.txt")               # only this command is in it
    assert text.strip() == "see /history.txt", text
    text = vm.run("history")
    assert "info box" not in text, text


def test_properties(vm):
    """The box with the properties opens, counts and closes."""
    for command in ("mkd /p", "mkd /p/box", "new /p/a.txt"):
        vm.run(command)
    vm.type("files /p &\n")
    vm.wait_for_color((500, 36), GREY)
    time.sleep(0.5)
    # The box is in the middle of the window, and as high as there is to say
    paper = vm.colors((640, 480))[0]

    def box(end):
        vm.wait_for_color((640, end - 4), (0xFB, 0xFB, 0xFC))
        vm.wait_for_color((640, end + 4), paper)
        vm.key("esc")
        vm.wait_for_color((640, 300), paper)

    vm.key("ctrl-i")
    box(404)                                        # a directory
    vm.key("down")
    vm.key("ctrl-i")
    box(394)                                        # a file
    vm.key("ctrl-a")
    vm.key("ctrl-i")
    box(374)                                        # both
    vm.key("alt-f4")
    time.sleep(0.4)
    vm.type("\n")
    vm.wait_for("files finished")


def test_wrapping(vm):
    """Text wraps again when a terminal gets another width, also what is being typed."""
    vm.type("cls\n")
    time.sleep(0.4)
    text = "abcdefghij" * 6
    vm.type("wrt " + text)
    for _ in range(3):
        vm.key("left")
    vm.click(681, 200, to=(401, 200))               # less than 50 columns
    time.sleep(0.5)
    vm.type("X")
    vm.click(401, 200, to=(881, 200))               # over 100
    time.sleep(0.5)
    vm.type("Y\n")
    result = text[:-3] + "XYhij"
    vm.wait_for("\n" + result + "\n")
    time.sleep(0.3)
    vm.click(881, 200, to=(401, 200))
    time.sleep(0.5)
    # The result takes up two rows now, after the command in two rows and an empty one
    vm.click(44, 56 + 3 * 16, to=(44 + 40 * 8, 56 + 4 * 16))
    vm.key("ctrl-c")
    vm.type("wrt =")
    vm.key("ctrl-v")
    vm.type("\n")
    vm.wait_for("\n=" + result + "\n")
    vm.wait_for(re.escape(PROMPT) + "$")
    vm.click(401, 200, to=(681, 200))               # as wide as before


def test_copy_progress(vm):
    """On a slow disk: cancel one copy, and let one finish."""
    vm.type("bigfile /desktop/big.bin 5000\n")
    vm.wait_for(r"checked 5000 KB.*\n", timeout=30)
    vm.type("files /root &\n")
    vm.wait_for_color((500, 36), GREY)
    time.sleep(1)
    window, button = (300, 300), (630, 482)
    bar, end = (215, 482), (560, 482)               # its first and last part
    vm.copy_with_ctrl(cell(0, 5), window)
    vm.wait_for_color(bar, BLUE)
    vm.click(*button)
    vm.wait_for_color(end, (0x2A, 0x33, 0x3F))
    vm.copy_with_ctrl(cell(0, 5), window)
    vm.wait_for_color(bar, BLUE)
    time.sleep(2)
    vm.wait_for_color(end, (0x2A, 0x33, 0x3F))
    vm.key("alt-f4")
    time.sleep(0.5)
    vm.type("\n")
    expect(vm.run("look /root/big.bin"), "big.bin")
    copies = []
    for path in ("::/desktop/big.bin", "::/root/big.bin"):
        copies.append(os.path.join(os.path.dirname(vm.log_path), str(len(copies))))
        linux("mcopy", "-n", "-i", vm.disk, path, copies[-1])
    with open(copies[0], "rb") as one, open(copies[1], "rb") as two:
        assert one.read() == two.read(), "the copy is different"
    assert os.path.getsize(copies[1]) == 5000 * 1024
    assert linux("mdir", "-b", "-i", vm.disk, "::/root").count("big") == 1


def test_text_menus(vm):
    """Copy from a terminal and paste into Notepad and back, with the menus."""
    vm.run("cls")
    vm.run("wrt magic words")                       # in row 2 of the terminal
    vm.click(44, 88, to=(40 + 10 * 8 + 4, 88))      # "magic words"
    vm.right_click(300, 300)
    vm.click(330, 300 + 4 + 11)                     # "Copy"
    vm.open_app("Notepad")
    vm.wait_for_color((500, 36), GREY)
    time.sleep(0.5)
    vm.right_click(400, 350)
    vm.click(430, 350 + 4 + 11)                     # "Paste"
    vm.type(" twice ")
    vm.right_click(400, 350)
    vm.click(430, 350 + 4 + 11)
    vm.right_click(400, 350)
    vm.click(430, 350 + 4 + 2 * 22 + 11)            # "Select all"
    vm.right_click(170, 206)                        # inside of the selected text
    vm.click(200, 206 + 4 + 11)                     # "Cut"
    time.sleep(0.3)
    vm.key("alt-f4")
    vm.type("n")
    vm.wait_for_color((500, 36), BLUE)
    vm.type("wrt ")
    vm.right_click(300, 300)
    vm.click(330, 300 + 4 + 11)                     # "Paste": nothing is selected
    time.sleep(0.3)
    vm.type("\n")
    expect(vm.wait_for(r"wrt .*\n\n.*\n"), "magic words twice magic words")
    # "Close" in a second terminal
    vm.right_click(300, 300)
    vm.click(330, 300 + 4 + 22 + 11)                # "New terminal"
    vm.wait_for_color((600, 36), GREY)
    time.sleep(0.3)
    vm.right_click(400, 350)
    vm.click(430, 350 + 4 + 2 * 22 + 11)
    vm.wait_for_color((600, 36), BLUE)


def test_calculator(vm):
    """The results are copied into a terminal."""
    def result(keys):
        vm.open_app("Calculator")
        time.sleep(0.6)
        vm.type(keys)
        vm.key("ctrl-c")
        vm.key("alt-f4")
        time.sleep(0.4)
        vm.type("wrt ")
        vm.key("ctrl-v")
        vm.type("\n")
        return vm.wait_for(r"wrt .*\n\n.*\n").splitlines()[-1]

    for keys, wanted in (("2+3*4=", "14"), ("0.1+0.2=", "0.3"), ("1/3=", "0.33333333333"),
                         ("200+10%=", "220"), ("5-*3=", "15"), ("1/3*3=", "1"),
                         ("8-9=/4=", "-0.25")):
        got = result(keys)
        assert got == wanted, "%s gave %s, not %s" % (keys, got, wanted)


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
FILE_TESTS = [test_boot, test_files, test_directories, test_moving, test_paths,
              test_editor_cursor, test_power_off]
REBOOT_TESTS = [test_after_reboot, test_power_off]
RAM_TESTS = [test_all_ram, test_big_file, test_power_off, test_big_file_on_linux]
PROGRAM_TESTS = [test_programs, test_program_files, test_keyboard_program,
                 test_disk_is_shared, test_power_off]
TASK_TESTS = [test_crashing_programs, test_multitasking, test_shell_restart,
              test_editor_holds_output, test_power_off]
DESKTOP_TESTS = [test_windows, test_apps, test_files_app, test_crashing_window,
                 test_quick_drag, test_power_off]
RESIZE_TESTS = [test_resize, test_power_off]
SETTINGS_TESTS = [test_settings, test_power_off]
SETTINGS_KEPT_TESTS = [test_settings_are_kept, test_power_off]
BAD_SETTINGS_TESTS = [test_bad_settings, test_power_off]
PICTURE_TESTS = [test_pictures, test_wallpaper, test_power_off]
PICTURE_KEPT_TESTS = [test_wallpaper_is_kept, test_power_off]
PAINT_TESTS = [test_paint, test_power_off]
TRASH_TESTS = [test_boot, test_trash, test_power_off]
TRASH_IN_RAM_TESTS = [test_boot_without_disk, test_trash, test_power_off]
SELECT_TESTS = [test_boot, test_selection, test_search, test_right_click, test_power_off]
SELECT_IN_RAM_TESTS = [test_boot_without_disk] + SELECT_TESTS[1:]
DRAG_TESTS = [test_boot, test_dragging, test_power_off]
DRAG_IN_RAM_TESTS = [test_boot_without_disk] + DRAG_TESTS[1:]
ICON_TESTS = [test_boot, test_icons, test_text_menus, test_power_off]
PLACE_TESTS = [test_boot, test_icon_places, test_power_off]
PLACES_KEPT_TESTS = [test_icon_places_are_kept, test_power_off]
MOVE_TESTS = [test_boot, test_drag_between_windows, test_power_off]
MOVE_IN_RAM_TESTS = [test_boot_without_disk] + MOVE_TESTS[1:]
REPLACE_TESTS = [test_boot, test_copy_and_replace, test_power_off]
REPLACE_IN_RAM_TESTS = [test_boot_without_disk] + REPLACE_TESTS[1:]
UNDO_TESTS = [test_boot, test_undo, test_power_off]
UNDO_IN_RAM_TESTS = [test_boot_without_disk] + UNDO_TESTS[1:]
FIND_TESTS = [test_find, test_properties, test_wrapping, test_replace, test_icon_properties,
              test_power_off]
LINES_TESTS = [test_boot, test_lines, test_word_wrap, test_search_history, test_screenshot, test_power_off,
               test_screenshot_on_linux]
HISTORY_KEPT_TESTS = [test_history_is_kept, test_power_off]
SORTING_TESTS = [test_boot, test_sorting, test_tab_key, test_power_off]
SORTING_IN_RAM_TESTS = [test_boot_without_disk] + SORTING_TESTS[1:]
PROGRESS_TESTS = [test_boot, test_copy_progress, test_power_off]
SEVERAL_TESTS = [test_boot, test_several_icons, test_power_off]
START_TESTS = [test_boot_without_disk, test_start_menu, test_unsaved_work, test_power_off_in_menu]
ICONS_IN_RAM_TESTS = [test_boot_without_disk] + ICON_TESTS[1:]
CALCULATOR_TESTS = [test_boot_without_disk, test_calculator, test_power_off]
COPY_TESTS = [test_copy_and_paste, test_power_off]
TEXT_TESTS = [test_text_mode, test_files, test_power_off]
LITTLE_RAM_TESTS = [test_little_ram, test_files, test_power_off]
NO_DISK_TESTS = [test_boot_without_disk, test_no_sound_card, test_files, test_calc,
                 test_long_input, test_directories, test_moving, test_date, test_power_off]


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

        def settings():
            disk = new_disk(workdir, "settings.img", programs)
            return (machine("settings", SETTINGS_TESTS, disk=disk) and
                    machine("settings-kept", SETTINGS_KEPT_TESTS, disk=disk) and
                    machine("settings-bad", BAD_SETTINGS_TESTS, disk=disk))

        def pictures():
            disk = new_disk(workdir, "pictures.img", programs)
            linux("mmd", "-i", disk, "::/root")
            path = os.path.join(workdir, "picture")
            make_png(path, (10, 200, 30), (250, 240, 20))
            linux("mcopy", "-i", disk, path, "::/root/one.png")
            for name, data in (("three.jpg", NORMAL_JPEG), ("two.jpeg", PROGRESSIVE_JPEG),
                               ("broken.jpg", NORMAL_JPEG[:100])):
                with open(path, "wb") as f:
                    f.write(data)
                linux("mcopy", "-i", disk, path, "::/root/" + name)
            return (machine("pictures", PICTURE_TESTS, disk=disk) and
                    machine("pictures-kept", PICTURE_KEPT_TESTS, disk=disk))

        def paint():
            disk = new_disk(workdir, "paint.img", programs)
            linux("mmd", "-i", disk, "::/root")
            if not machine("paint", PAINT_TESTS, disk=disk):
                return False
            path = os.path.join(workdir, "art.bmp")
            linux("mcopy", "-n", "-i", disk, "::/root/art.bmp", path)
            with open(path, "rb") as f:
                data = f.read()
            # 640 x 400 pixels, rows from bottom to top; (138, 136) is in the box
            assert len(data) == 54 + 640 * 400 * 3, len(data)
            at = 54 + ((399 - 136) * 640 + 138) * 3
            assert data[at:at + 3] == b"\x31\x31\xE0", data[at:at + 3]
            return True

        def text_mode():
            return machine("text", TEXT_TESTS, kernel=kernel)

        def trash():
            return machine("trash", TRASH_TESTS, disk=new_disk(workdir, "trash.img", programs))

        def select():
            return machine("select", SELECT_TESTS, disk=new_disk(workdir, "select.img", programs))

        def select_in_ram():
            return machine("select-in-ram", SELECT_IN_RAM_TESTS)

        def drag():
            return machine("drag", DRAG_TESTS, disk=new_disk(workdir, "drag.img", programs))

        def drag_in_ram():
            return machine("drag-in-ram", DRAG_IN_RAM_TESTS)

        def icons():
            return machine("icons", ICON_TESTS, disk=new_disk(workdir, "icons.img", programs))

        def places():
            disk = new_disk(workdir, "places.img", programs)
            return (machine("places", PLACE_TESTS, disk=disk) and
                    machine("places-kept", PLACES_KEPT_TESTS, disk=disk))

        def move():
            return machine("move", MOVE_TESTS, disk=new_disk(workdir, "move.img", programs))

        def move_in_ram():
            return machine("move-in-ram", MOVE_IN_RAM_TESTS)

        def replace():
            return machine("replace", REPLACE_TESTS, disk=new_disk(workdir, "replace.img", programs))

        def replace_in_ram():
            return machine("replace-in-ram", REPLACE_IN_RAM_TESTS)

        def undo():
            return machine("undo", UNDO_TESTS, disk=new_disk(workdir, "undo.img", programs))

        def undo_in_ram():
            return machine("undo-in-ram", UNDO_IN_RAM_TESTS)

        def find():
            disk = new_disk(workdir, "find.img", programs)
            return (machine("find", FIND_TESTS, disk=disk) and
                    machine("history-kept", HISTORY_KEPT_TESTS, disk=disk))

        def lines():
            return machine("lines", LINES_TESTS, disk=new_disk(workdir, "lines.img", programs))

        def sorting():
            return machine("sorting", SORTING_TESTS, disk=new_disk(workdir, "sorting.img", programs))

        def sorting_in_ram():
            return machine("sorting-in-ram", SORTING_IN_RAM_TESTS)

        def progress():
            return machine("progress", PROGRESS_TESTS, disk_speed=4000000,
                           disk=new_disk(workdir, "progress.img", programs))

        def several():
            return machine("several", SEVERAL_TESTS, disk=new_disk(workdir, "several.img", programs))

        def start_menu():
            return machine("start-menu", START_TESTS)

        def icons_in_ram():
            return machine("icons-in-ram", ICONS_IN_RAM_TESTS)

        def trash_in_ram():
            return machine("trash-in-ram", TRASH_IN_RAM_TESTS)

        def calculator():
            return machine("calculator", CALCULATOR_TESTS)

        def little_ram():
            return machine("little-ram", LITTLE_RAM_TESTS, ram="8M")

        groups = [desktop, resize, copy, sound, settings, pictures, paint, files, ram, run_programs, tasks,
                  trash, trash_in_ram, select, select_in_ram, drag, drag_in_ram, icons,
                  icons_in_ram, places, move, move_in_ram, replace,
                  replace_in_ram, undo, undo_in_ram, find, lines, sorting, sorting_in_ram, progress, several, start_menu,
                  calculator, no_disk, text_mode, little_ram]
        with concurrent.futures.ThreadPoolExecutor(len(groups)) as pool:
            passed = all(list(pool.map(lambda group: group(), groups)))
    print("All tests passed." if passed else "Some tests FAILED.")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
