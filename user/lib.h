/* ============================================================================
 * user/lib.h — Functions for MiniOS programs
 *
 * Functions that return an int return a negative ERR_ code on failure;
 * error_text() turns it into words.
 * ============================================================================ */

#ifndef LIB_H
#define LIB_H

#include <stddef.h>
#include <stdint.h>
#include "../include/colors.h"
#include "../include/keys.h"
#include "../include/path.h"
#include "../include/string.h"
#include "../include/syscall.h"

/* The most columns a terminal can have */
#define MAX_COLS  128

/* Running */
void     exit(int code) __attribute__((noreturn));
void     sleep_ms(uint32_t milliseconds);
uint32_t uptime_ms(void);
int      my_id(void);

/* Printing */
int      write(const char *text, size_t length);
void     print(const char *text);
void     print_char(char c);
void     print_number(int number);
void     printf(const char *format, ...);        /* see include/format.h */
const char *error_text(int error);

/* Terminal */
int      read_key(void);                         /* fails in the background */
int      read_line(char *buffer, size_t size);   /* returns the length */
void     get_size(int *rows, int *cols);         /* of the terminal. Full-screen programs
                                                   read KEY_RESIZE when it changes */
void     clear_screen(void);
void     set_color(vga_color_t text, vga_color_t background);
void     move_cursor(int row, int col);
void     get_cursor(int *row, int *col);
void     put_at(int row, int col, const char *text, size_t length);
void     hold_output(int on);                    /* of background programs */

/* Sound: 48000 frames per second, each one sample for the left and one for the
 * right. The program can go on while it is played. */
#define SOUND_RATE  48000
int      play(const int16_t *samples, int frames);
int      beep(int frequency, int ms);            /* in Hz; 0 = silence */
int      volume(int percent);                    /* -1 = only tell it */

/* Copy and paste */
int      copy_text(const char *text, size_t length);
int      paste_text(char **text);                /* adds a '\0'; free() it. Returns the length */

/* Files that are dragged with the mouse, see SYS_DRAG */
int      start_drag(const char *paths, size_t length, const char *label);
int      remember_change(const char *text, size_t length, int kind);   /* for history.h */
int      last_change(char **text, int redo);
int      dropped_paths(char **paths);            /* like paste_text() */

/* Files */
int      file_size(const char *path);
int      read_file(const char *path, uint32_t offset, void *buffer, size_t size);
int      write_file(const char *path, const void *data, size_t size);
int      append_file(const char *path, const void *data, size_t size, uint32_t expected);
                                   /* add to the end; `expected`: how large it will get */
int      load_file(const char *path, char **text);   /* adds a '\0'; free() it.
                                                        Returns the size */
int      file_info(const char *path, file_info_t *info);
int      is_directory(const char *path);
int      create_file(const char *path);
int      make_directory(const char *path);
int      make_parents(const char *path);             /* the directories it is in */
int      delete_file(const char *path);              /* or empty directory */
int      is_system_directory(const char *path);   /* /bin, /root, /desktop, /trash: they have to stay */
int      copy_file(const char *from, const char *to);   /* or a whole directory. Both
                                                   paths start with '/'; `to` must not exist */
void     watch_copying(int (*step)(uint32_t kb));   /* call this for each piece that is
                                                   copied. If it does not return 0, copying
                                                   stops with ERR_STOPPED and leaves nothing */
uint32_t size_in_kb(const char *path);             /* also of all files in a directory */
int      delete_all(const char *path);               /* also a directory that is not empty */
int      free_name(const char *directory, const char *name, char *path);
                                   /* `path` becomes the path for a new file: if there
                                      is an "a.txt" already, that of "a 2.txt" */
int      find_files(const char *directory, const char *text, int max, file_info_t **results);
                                   /* everything below it with `text` in its name; upper and
                                      lower case are the same. The names of the results are
                                      whole paths. Leaves out the trash. free() them. Returns
                                      how many, at most `max` */
int      same_path(const char *a, const char *b);
int      is_inside(const char *path, const char *directory);
int      move_file(const char *from, const char *to);   /* also renames; directories, too */
int      go_to_directory(const char *path);
int      read_directory(const char *path, file_info_t **entries);
                                   /* sorted by name; free() it. Returns how many */

/* Memory */
void    *more_memory(size_t bytes);              /* zeroed; NULL if none left */
void    *malloc(size_t bytes);
void     free(void *memory);

/* Other programs */
int      start_program(const char *path, const char *line);  /* returns its id */
int      wait_for(int id, task_result_t *result);
int      collect(task_result_t *result);         /* id of one that ended, or 0 */
int      kill(int id);
int      list_tasks(task_info_t *tasks, int max);

/* The machine */
int      get_time(rtc_time_t *time);
int      get_system(system_info_t *info);
int      get_settings(settings_t *settings);
int      change_settings(const settings_t *settings, int save);
void     zone_text(char *text, int zone);         /* e.g. "UTC+5:30", for a time_zone.
                                                    Needs up to 10 characters */
int      get_screen(screen_info_t *screen);
int      copy_screen(uint32_t *pixels, int width, int height);   /* without the pointer */
int      show_wallpaper(const uint32_t *pixels, int width, int height);   /* see picture.h */
void     notice(const char *text);                /* above the taskbar for a few seconds */
int      power_off(int anyway);                    /* return only if there is unsaved work */
int      restart(int anyway);                      /* and `anyway` is 0 */
void     set_unsaved(int yes);                     /* do we have any? */

/* Helpers */
void     join_arguments(int argc, char **argv, int first, char *path);
                                   /* put a file name with spaces together again */
int      to_number(const char *text);
int      has_ending(const char *name, const char *ending);   /* e.g. ".txt"; "A.TXT" has it, too */
int      is_picture(const char *name);           /* that /bin/pictures can show */

#endif /* LIB_H */
