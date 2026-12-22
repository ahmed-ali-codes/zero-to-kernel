/* ============================================================================
 * include/syscall.h — System Calls
 *
 * Purpose : What programs can ask the kernel to do. Shared by the kernel and
 *           the programs in user/.
 *
 * A program puts the call number in EAX and up to four arguments in EBX, ECX,
 * EDX and ESI, then runs "int 0x80". The result comes back in EAX; negative
 * means the call failed (see the ERR_ codes). Paths are relative to the
 * program's current directory.
 *
 * Never change a number: programs already on somebody's disk use them.
 * ============================================================================ */

#ifndef SYSCALL_H
#define SYSCALL_H

#include <stdint.h>
#include "path.h"

#define SYSCALL_VECTOR  0x80

/* Running */
#define SYS_EXIT        0   /* (code)                       does not return    */
#define SYS_SLEEP       3   /* (milliseconds)                                  */
#define SYS_UPTIME      4   /* ()                           milliseconds       */
#define SYS_ID          5   /* ()                           own task id        */
#define SYS_GROW        9   /* (bytes)                      more memory: start
                                                            address, or 0      */
/* Text on the terminal */
#define SYS_WRITE       1   /* (text, length)               print              */
#define SYS_READ_KEY    2   /* ()                           wait for a key; an
                                                            error in the
                                                            background         */
#define SYS_CLEAR      10   /* ()                                              */
#define SYS_COLOR      11   /* (text, background)           see colors.h       */
#define SYS_CURSOR     12   /* (row, column)                move it, -1 leaves
                                                            it; row * 256 +
                                                            column             */
#define SYS_PUT_AT     13   /* (row, column, text, length)  without moving the
                                                            cursor             */
#define SYS_HOLD       14   /* (on)                         make background
                                                            programs wait
                                                            before printing    */
#define SYS_TEXT_SIZE  33   /* ()                           rows * 256 +
                                                            columns            */
/* Files */
#define SYS_FILE_SIZE   6   /* (path)                       bytes              */
#define SYS_READ_FILE   7   /* (path, offset, buffer, size) bytes read         */
#define SYS_WRITE_FILE  8   /* (path, data, size)           replaces the file  */
#define SYS_FILE_INFO  15   /* (path, file_info_t *, its size)                 */
#define SYS_LIST_DIR   16   /* (path, file_info_t *, max, size of one) entries */
#define SYS_CREATE     17   /* (path, is_directory)                            */
#define SYS_DELETE     18   /* (path)                                          */
#define SYS_GO_TO      19   /* (path)                       change directory   */

/* Other programs */
#define SYS_START      20   /* (path, command line)         task id            */
#define SYS_WAIT       21   /* (id, task_result_t *)        lend it the
                                                            keyboard until it
                                                            ends               */
#define SYS_COLLECT    22   /* (task_result_t *)            id of a program we
                                                            started that has
                                                            ended, or 0        */
#define SYS_KILL       23   /* (id)                                            */
#define SYS_TASKS      24   /* (task_info_t *, max)         number of tasks    */

/* The machine */
#define SYS_TIME       25   /* (rtc_time_t *)               date and time in
                                                            the time zone of
                                                            the settings       */
#define SYS_SYSTEM     26   /* (system_info_t *)            memory and disk    */
#define SYS_POWER      27   /* (POWER_OFF or POWER_RESTART, anyway)    ERR_UNSAVED if
                                                            work would be lost and
                                                            `anyway` is 0      */

/* Windows. A program draws in its own memory and passes the result on. */
#define SYS_WINDOW_OPEN   28   /* (title, width, height)    window id          */
#define SYS_WINDOW_DRAW   29   /* (id, pixels, rect_t *)    show this part of
                                                            the pixels, which
                                                            are 0xRRGGBB for
                                                            the whole window   */
#define SYS_WINDOW_EVENT  30   /* (event_t *, timeout)      1, or 0 if nothing
                                                            happened for that
                                                            many milliseconds;
                                                            -1 waits forever   */
#define SYS_WINDOW_CLOSE  31   /* (id)                                         */
#define SYS_TERMINAL      32   /* (command line)            open a terminal and
                                                            run it there; ""
                                                            for only a shell   */

#define SYS_WINDOW_LIMITS 34   /* (id, width, height)       let the user change
                                                            the size, but not
                                                            below this         */
#define SYS_WINDOW_SIZE   35   /* (id, width, height)       after EVENT_RESIZE:
                                                            the size of the
                                                            pixels from now on */

/* Copy and paste. All programs and terminals share one piece of text. */
#define SYS_COPY          36   /* (text, length)                               */
#define SYS_PASTE         37   /* (buffer, size)            length of the text;
                                                            fills the buffer
                                                            as far as it goes  */

/* Sound */
#define SYS_SOUND         38   /* (samples, frames)         play this. A frame is
                                                            two 16-bit samples,
                                                            left and right;
                                                            48000 per second.
                                                            Waits if more than
                                                            170 ms are queued  */
#define SYS_VOLUME        39   /* (0 to 100, or -1)         the volume; not kept
                                                            after a restart    */

/* What the user has chosen */
#define SYS_SETTINGS      40   /* (settings_t *)            read them          */
#define SYS_CHANGE        41   /* (settings_t *, save)      use these; save = 1
                                                            keeps them after a
                                                            restart            */
#define SYS_SCREEN        42   /* (screen_info_t *)                            */
#define SYS_WALLPAPER     43   /* (pixels, width, height)   a picture behind the
                                                            windows, exactly as
                                                            large as the screen;
                                                            pixels = 0: none   */

/* More about files */
#define SYS_MOVE          44   /* (path, new path)          move or rename a
                                                            file or directory  */

/* Dragging files with the mouse, also to other windows and the desktop */
#define SYS_DRAG          45   /* (paths, length, label)    after EVENT_MOUSE_DOWN
                                                            in our window. Tabs
                                                            separate the paths;
                                                            the label is shown
                                                            at the pointer     */
#define SYS_DROPPED       46   /* (buffer, size)            the paths dragged last;
                                                            works like SYS_PASTE */
#define SYS_NOTICE        47   /* (text)                    show it above the
                                                            taskbar for a few
                                                            seconds            */

#define SYS_UNSAVED       48   /* (yes)                     would ending us lose work
                                                            of the user? Asked
                                                            about before MiniOS
                                                            is powered off     */

#define SYS_APPEND        49   /* (path, data, size, expected)  add to the end of a
                                                            file. `expected` is how
                                                            large it will get: fails
                                                            at once without room   */

#define SYS_REMEMBER      50   /* (text, length, kind)      a change that can be
                                                            undone, see undo.h    */
#define SYS_UNDO          51   /* (buffer, size, redo)      the last one; it is
                                                            forgotten if the buffer
                                                            was large enough.
                                                            Returns the length    */

#define SYS_SCREENSHOT    52   /* (pixels, width, height)   copy what is on the screen,
                                                            without the mouse pointer;
                                                            size as in SYS_SCREEN */

/* Kinds of changes */
#define CHANGE_NEW     0        /* nothing can be redone after it */
#define CHANGE_UNDONE  1        /* the way back from an undo: this is for redo */
#define CHANGE_REDONE  2

#define POWER_OFF      0
#define POWER_RESTART  1

/* --------------------------------------------------------------------------
 * Errors
 * -------------------------------------------------------------------------- */
#define ERR_FAILED         (-1)     /* impossible request */
#define ERR_NOT_FOUND      (-2)
#define ERR_NOT_EMPTY      (-3)
#define ERR_NO_SPACE       (-4)
#define ERR_IO             (-5)
#define ERR_BAD_NAME       (-6)
#define ERR_EXISTS         (-7)
#define ERR_NO_DIRECTORY   (-8)
#define ERR_IS_DIRECTORY   (-9)
#define ERR_PATH_TOO_LONG  (-10)
#define ERR_NO_MEMORY      (-11)
#define ERR_NOT_PROGRAM    (-12)
#define ERR_OTHER_SYSTEM   (-13)
#define ERR_DAMAGED        (-14)
#define ERR_TOO_MANY       (-15)
#define ERR_NO_GRAPHICS    (-16)
#define ERR_NO_SOUND       (-17)
#define ERR_INTO_ITSELF    (-18)
#define ERR_UNSAVED        (-19)
#define ERR_STOPPED        (-20)

/* --------------------------------------------------------------------------
 * Data passed between the kernel and programs
 * -------------------------------------------------------------------------- */
#define TASK_NAME_MAX  24

typedef struct {
    char name[PATH_MAX];            /* without the directory part */
    int  size;
    int  is_dir;
    uint32_t modified;              /* see below; 0 = unknown. Programs from before
                                       this was added pass 0 as the size, and do
                                       not get it */
} file_info_t;

/* Date and time in one number, as FAT stores them: a later time is a larger number */
#define PACK_TIME(year, month, day, hour, minute, second) \
    (((uint32_t)(year) - 1980) << 25 | (uint32_t)(month) << 21 | (uint32_t)(day) << 16 | \
     (uint32_t)(hour) << 11 | (uint32_t)(minute) << 5 | (uint32_t)(second) / 2)
#define PACKED_YEAR(t)    (((t) >> 25) + 1980)
#define PACKED_MONTH(t)   ((t) >> 21 & 15)
#define PACKED_DAY(t)     ((t) >> 16 & 31)
#define PACKED_HOUR(t)    ((t) >> 11 & 31)
#define PACKED_MINUTE(t)  ((t) >> 5 & 63)

typedef enum { TASK_FINISHED, TASK_STOPPED, TASK_CRASHED } task_end_t;

typedef struct {
    char name[TASK_NAME_MAX];
    int  end;                       /* task_end_t */
    int  code;                      /* what main() returned */
} task_result_t;

typedef enum { TASK_READY, TASK_WAITING, TASK_SLEEPING, TASK_ENDED } task_status_t;

typedef struct {
    int  id;
    char name[TASK_NAME_MAX];
    int  status;                    /* task_status_t */
} task_info_t;

typedef enum {
    EVENT_KEY = 1,                  /* key, modifiers: see keys.h */
    EVENT_MOUSE_DOWN,               /* x, y: from the window's top left corner;
                                       modifiers: held on the keyboard */
    EVENT_MOUSE_UP,
    EVENT_MOUSE_MOVE,
    EVENT_SCROLL,                   /* key: steps, positive = towards the user */
    EVENT_CLOSE,                    /* the user wants the window to go away */
    EVENT_RESIZE,                   /* x, y: wanted width and height */
    EVENT_RIGHT_DOWN,               /* the right mouse button, like EVENT_MOUSE_DOWN */
    EVENT_DRAG,                     /* files are dragged over us, at x, y; -1, -1: no more */
    EVENT_DROP,                     /* and dropped here, see SYS_DROPPED; with
                                       MOD_CTRL, they are to be copied */
} event_type_t;

typedef struct {
    int window;                     /* id */
    int type;                       /* event_type_t */
    int x, y;
    int key, modifiers;
} event_t;

typedef struct {
    uint16_t year;                  /* full year, e.g. 2026 */
    uint8_t  month;                 /* 1-12 */
    uint8_t  day;                   /* 1-31 */
    uint8_t  hour;                  /* 0-23 */
    uint8_t  minute;                /* 0-59 */
    uint8_t  second;                /* 0-59 */
} rtc_time_t;

#define SETTINGS_FILE  "/settings.txt"
#define MAX_TIME_ZONE  (14 * 60)

typedef struct {
    int      volume;                /* 0-100 */
    int      time_zone;             /* minutes ahead of UTC; negative = behind */
    uint32_t background_top;        /* colours of the desktop, 0xRRGGBB */
    uint32_t background_bottom;
    uint32_t accent;                /* the active window */
} settings_t;

#define SETTINGS_DEFAULT  {70, 0, 0x1B2A41, 0x3F6B7D, 0x2F6FDE}

typedef struct {
    int width, height;
    int has_wallpaper;
} screen_info_t;

typedef struct {
    uint32_t ram_kb, ram_free_kb;
    uint32_t heap_bytes;            /* used by the kernel */
    uint32_t disk_kb, disk_free_kb;
    char     storage[32];           /* where files are kept */
} system_info_t;

#endif /* SYSCALL_H */
