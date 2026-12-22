/* ============================================================================
 * user/shell.c — MiniOS Interactive Command Shell
 *
 * Purpose : Reads commands, carries out the built-in ones and starts programs
 *           for all others. The shell is a normal program: if it crashes, the
 *           kernel starts a new one.
 * ============================================================================ */

#include "complete.h"
#include "open_path.h"

#define INPUT_MAX 256

static char input_buf[INPUT_MAX];
#define TEXT_MAX  1024 /* longest line typed into "write", "notes" and "fm" */
static char text_buf[TEXT_MAX];

/* History tracking */
#define HISTORY_MAX 50
#define HISTORY_SHOWN 20
#define HISTORY_FILE "/history.txt"
#define HISTORY_FILE_MAX 8192 /* a new shell shortens the file if it is longer */
#define FIND_MAX 200
static char shell_history[HISTORY_MAX][INPUT_MAX];
static int history_count = 0;
static int total_commands_run = 0;

/* Terminal default text color */
static vga_color_t shell_text_color = COLOR_WHITE;


/* Todo tracking */
#define NOTE_TITLE_MAX 20 /* title characters kept in a note's filename */
#define TODO_MAX 20
typedef struct {
  int id;
  int done;
  char text[64];
} todo_item_t;
static todo_item_t todos[TODO_MAX];
static int todo_count = 0;
static int todo_next_id = 1;
static char current_dir[PATH_MAX] = "/root";

/* Turn `arg` into an absolute path in `out_path` (PATH_MAX bytes).
 * Returns 0 on success; prints an error and returns -1 if it does not fit. */
static int resolve_path(const char *arg, char *out_path) {
  if (path_resolve(current_dir, arg, out_path) == 0) return 0;
  printf("\nError: path too long (max %d chars).\n", PATH_MAX - 1);
  return -1;
}

static const char *skip_spaces(const char *s) {
  while (*s == ' ' || *s == '\t')
    s++;
  return s;
}

/* Split "first rest of the line" into two strings of INPUT_MAX bytes.
 * Returns 0 on success, -1 if there are not two parts. */
static int split_two(const char *arg, char *first, char *second) {
  const char *space = strchr(arg, ' ');
  if (!space) return -1;
  size_t len = (size_t)(space - arg);
  memcpy(first, arg, len);
  first[len] = '\0';
  strcpy(second, skip_spaces(space));
  return *second ? 0 : -1;
}

/* Print why something failed */
static void print_error(const char *path, int error) {
  printf("Error: '%s': %s.\n", path, error_text(error));
}

/* Load a whole text file; release it with free(). Prints an error and
 * returns NULL if that is not possible. */
static char *load_text(const char *path, int *size) {
  char *text;
  int n = load_file(path, &text);
  if (n < 0) {
    print_error(path, n);
    return NULL;
  }
  if (size) *size = n;
  return text;
}

/* Write a file that may exist already. Returns 0 on success, or prints an
 * error and returns -1. */
static int save_text(const char *path, const char *text, int size) {
  int result = write_file(path, text, size);
  if (result >= 0) return 0;
  print_error(path, result);
  return -1;
}

/* Move or rename. Returns 0 on success, or prints an error and returns -1. */
static int move(const char *src, const char *dst) {
  size_t len = strlen(src);
  if (strcmp(src, "/bin") == 0 || strcmp(src, "/root") == 0 || strcmp(src, "/") == 0) {
    printf("Error: '%s' is a system directory.\n", src);
    return -1;
  }
  if (strncmp(current_dir, src, len) == 0 && (current_dir[len] == '/' || !current_dir[len])) {
    print("Error: cannot move the current directory.\n");
    return -1;
  }
  int result = move_file(src, dst);
  if (result < 0) print_error(result == ERR_NOT_FOUND ? src : dst, result);
  return result;
}

/* --------------------------------------------------------------------------
 * Directory listings
 * -------------------------------------------------------------------------- */
#define NOTE_PREFIX "note_"

static void list_entry(const char *name, const file_info_t *entry) {
  if (entry->is_dir) {
    set_color(COLOR_LIGHT_BLUE, COLOR_BLACK);
    printf("  %-24s  <DIR>\n", name);
    set_color(shell_text_color, COLOR_BLACK);
  } else {
    printf("  %-24s  (%d bytes)\n", name, entry->size);
  }
}

/* List a directory, or only the notes in it */
static void list_directory(const char *path, int only_notes) {
  file_info_t *entries;
  int shown = 0, prefix = only_notes ? strlen(NOTE_PREFIX) : 0;
  int count = read_directory(path, &entries);
  if (count < 0) {
    print_error(path, count);
    return;
  }
  for (int i = 0; i < count; i++) {
    if (only_notes && (entries[i].is_dir || strncmp(entries[i].name, NOTE_PREFIX, prefix) != 0))
      continue;
    list_entry(entries[i].name + prefix, &entries[i]);
    shown++;
  }
  const char *what = only_notes ? "note" : "item";
  if (shown == 0) printf("  (no %ss)\n", only_notes ? what : "file");
  else printf("  %d %s(s)\n", shown, what);
  free(entries);
}

static int count_below(const char *path) {
  file_info_t *entries;
  int count = read_directory(path, &entries);
  if (count < 0) return 0;
  int total = count;
  for (int i = 0; i < count; i++) {
    char below[PATH_MAX];
    if (entries[i].is_dir && path_resolve(path, entries[i].name, below) == 0)
      total += count_below(below);
  }
  free(entries);
  return total;
}

/* `last` has one flag per level: was that ancestor the last one in its list? */
#define MAX_DEPTH (PATH_MAX / 2)

static void print_tree(const char *path, int depth, char *last) {
  file_info_t *entries;
  int count = read_directory(path, &entries);
  if (count < 0) {
    print_error(path, count);
    return;
  }
  for (int i = 0; i < count; i++) {
    for (int d = 0; d < depth; d++) printf("%c   ", last[d] ? ' ' : 179); /* │ */
    last[depth] = (i == count - 1);
    printf("%c%c%c ", last[depth] ? 192 : 195, 196, 196); /* └── or ├── */
    if (!entries[i].is_dir) {
      printf("%s\n", entries[i].name);
      continue;
    }
    set_color(COLOR_LIGHT_BLUE, COLOR_BLACK);
    printf("%s/\n", entries[i].name);
    set_color(shell_text_color, COLOR_BLACK);

    char below[PATH_MAX];
    if (depth + 1 < MAX_DEPTH && path_resolve(path, entries[i].name, below) == 0)
      print_tree(below, depth + 1, last);
  }
  free(entries);
}

static char *mini_strstr(const char *haystack, const char *needle) {
  if (!*needle) return (char *)haystack;
  for (const char *h = haystack; *h; h++) {
    const char *h1 = h;
    const char *n1 = needle;
    while (*h1 && *n1 && *h1 == *n1) {
      h1++;
      n1++;
    }
    if (!*n1) return (char *)h;
  }
  return NULL;
}

/* Move the cursor back by some characters, or forward if negative. The text
 * may take up more than one row. */
static void cursor_back(int count) {
  int rows, cols, row, col;
  get_size(&rows, &cols);
  get_cursor(&row, &col);
  int at = row * cols + col - count;
  if (at < 0) at = 0;
  move_cursor(at / cols, at % cols);
}

/* Programs may leave the cursor in the middle of a line */
static void start_of_line(void) {
  int row, col;
  get_cursor(&row, &col);
  if (col != 0) print_char('\n');
}

static void print_prompt(void) {
  start_of_line();
  set_color(COLOR_LIGHT_CYAN, COLOR_BLACK);
  print("minios:");
  set_color(COLOR_LIGHT_BLUE, COLOR_BLACK);
  print(current_dir);
  set_color(COLOR_LIGHT_GREEN, COLOR_BLACK);
  print("> ");
  set_color(shell_text_color, COLOR_BLACK);
}

/* Two columns so the whole list fits on one screen */
static const char *const command_list[][2] = {
    {"cmds            - show this list", "cls             - clear the screen"},
    {"ref [cmd]       - explain a command", "run [prog] [&]  - run (& = background)"},
    {"osinfo, ver     - about MiniOS", "sysinfo         - system dashboard"},
    {"new [file]      - create a file", "mkd [dir]       - create a directory"},
    {"edit [file]     - open in MiniEdit", "deld [dir]      - delete empty dir"},
    {"write [file]    - write one line", "goto [dir]      - change directory"},
    {"see [file]      - show contents", "wdir            - show current dir"},
    {"del [file]      - delete a file", "laf             - list files"},
    {"cpy [src] [dst] - copy a file", "dtree           - directory tree"},
    {"mov [src] [dir] - move into dir", "disk            - filesystem stats"},
    {"rename [a] [b]  - rename a file", "fm              - file manager"},
    {"look [file]     - check file exists", "hunt [file] [w] - find word in file"},
    {"cnt [file]      - count words/lines", "top [file] [n]  - first n lines"},
    {"notes [opts]    - new/list/view", "btm [file] [n]  - last n lines"},
    {"todo [opts]     - add/list/done/clear", "calc [expr]     - e.g. calc 5 + 3"},
    {"passgen [len]   - make a password", "color [name]    - text colour"},
    {"flip, dice      - toss a coin, roll", "tasks           - running programs"},
    {"wrt [text]      - print text", "history         - last commands"},
    {"date            - date and time", "alive           - time since boot"},
    {"memo            - memory usage", "whoiam          - current user"},
    {"splash          - welcome banner", "exit            - close this shell"},
    {"play [file]     - play a WAV file", "volume [0-100]  - how loud"},
    {"settings        - volume, colours", "pictures [file] - picture viewer"},
    {"wallpaper [f]   - desktop picture", "paint [file]    - draw pictures"},
    {"bye, rst        - power off, restart", "kill [id]       - stop a program"},
    {"find [name]     - search for files", "open [name]     - open like in Files"},
};

/* The names in command_list, each with a space after it */
static const char *command_names(void) {
  static char names[640];
  if (names[0]) return names;
  for (size_t i = 0; i < 2 * sizeof(command_list) / sizeof(command_list[0]); i++) {
    const char *p = command_list[i / 2][i % 2];
    for (int more = 1; more; p += 2) {
      const char *start = p;
      while (*p >= 'a' && *p <= 'z') p++;
      more = *p == ','; /* "bye, rst" */
      if (strlen(names) + (size_t)(p - start) + 2 > sizeof(names)) return names;
      strncat(names, start, (size_t)(p - start));
      strcat(names, " ");
    }
  }
  return names;
}

/* In columns, as many as fit */
static void list_names(const completion_t *c) {
  int rows, cols, widest = 0;
  get_size(&rows, &cols);
  for (int i = 0; i < c->count; i++) {
    int width = strlen(c->names[i].name) + c->names[i].is_dir;
    if (width > widest) widest = width;
  }
  int across = (cols - 1) / (widest + 2);
  if (across < 1) across = 1;
  int down = (c->count + across - 1) / across;
  int shown = down < rows - 3 ? down : rows - 3; /* the line must stay in sight */
  for (int row = 0; row < shown; row++) {
    for (int i = row; i < c->count; i += down) {
      const file_info_t *name = &c->names[i];
      if (name->is_dir) set_color(COLOR_LIGHT_BLUE, COLOR_BLACK);
      printf("%s%s", name->name, name->is_dir ? "/" : "");
      set_color(shell_text_color, COLOR_BLACK);
      int width = strlen(name->name) + name->is_dir;
      for (; i + down < c->count && width < widest + 2; width++) print_char(' ');
    }
    print_char('\n');
  }
  if (shown < down) printf("... %d names in all\n", c->count);
}

/* The Tab key: complete the word before the cursor as far as that is clear. If
 * there is nothing to add, show what is possible. Returns the new cursor. */
static int complete_word(char *buf, size_t len, int cursor) {
  completion_t c;
  if (complete(buf, cursor, current_dir, command_names(), &c) < 0 || c.count == 0) {
    return cursor;
  }
  int typed = cursor - c.start, added = strlen(c.text) - typed, line_len = strlen(buf);
  /* There is a space already */
  if (c.count == 1 && !c.names[0].is_dir && buf[cursor] == ' ') added--;
  if (added == 0 && c.count > 1) {
    cursor_back(cursor - line_len);
    print_char('\n');
    list_names(&c);
    print_prompt();
    print(buf);
    cursor_back(line_len - cursor);
  } else if (line_len + added < (int)len) {
    for (int i = line_len; i >= cursor; i--) buf[i + added] = buf[i];
    memcpy(buf + c.start, c.text, (size_t)(typed + added));
    cursor_back(typed);
    print(buf + c.start);
    cursor += added;
    cursor_back(line_len + added - cursor);
  }
  free(c.names);
  return cursor;
}

/* Put another text where `length` characters are, with the cursor at `cursor` */
static void show_instead(int length, int cursor, const char *text) {
  char blank[INPUT_MAX + 80];
  memset(blank, ' ', sizeof(blank));
  cursor_back(cursor);
  write(blank, (size_t)length);
  cursor_back(length);
  print(text);
}

static char small(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static int has_word(const char *line, const char *word) {
  for (; *line; line++) {
    int i = 0;
    while (word[i] && small(line[i]) == small(word[i])) i++;
    if (!word[i]) return 1;
  }
  return 0;
}

/* The newest command before number `from` that has the word in it, or -1. The same
 * command as number `not` does not count (-1 = all do). */
static int find_command(const char *word, int from, int not) {
  for (int i = from - 1; word[0] && i >= 0; i--) {
    if (not >= 0 && strcmp(shell_history[i], shell_history[not]) == 0) continue;
    if (has_word(shell_history[i], word)) return i;
  }
  return -1;
}

/* Ctrl+R. Puts the command that was found into `buf`; Escape leaves it as it was. The
 * cursor is at the end then. Returns the key that ended the search, or 0. */
static int search_history(char *buf, int cursor) {
  char word[40] = "", view[INPUT_MAX + 80];
  int  length = strlen(buf), found = -1;

  while (1) {
    strcpy(view, "[search: ");
    strcat(view, word);
    strcat(view, "] ");
    strcat(view, found >= 0 ? shell_history[found] : word[0] ? "not found" : "");
    show_instead(length, cursor, view);
    length = cursor = strlen(view);

    int c = read_key(), size = strlen(word);
    if (c < 0) exit(1);
    if (c == KEY_SEARCH) {
      int older = found >= 0 ? find_command(word, found, found) : -1;
      if (older >= 0) found = older;
    } else if (c == KEY_BACKSPACE) {
      if (size) word[size - 1] = '\0';
      found = find_command(word, history_count, -1);
    } else if (c >= 32 && c < 127) {
      if (size == sizeof(word) - 1) continue;
      word[size] = (char)c;
      word[size + 1] = '\0';
      found = find_command(word, found >= 0 ? found + 1 : history_count, -1);
    } else {
      if (c != KEY_ESC && found >= 0) strcpy(buf, shell_history[found]);
      show_instead(length, cursor, buf);
      return c == KEY_ESC || (c == KEY_ENTER && found < 0) ? 0 : c;
    }
  }
}

static void shell_readline(char *buf, size_t len) {
  int line_len = 0;
  int cursor_pos = 0;
  int history_idx = history_count;

  buf[0] = '\0';

  while (1) {
    int c = read_key();
    if (c < 0) exit(1); /* no keyboard: started in the background */
    if (c == KEY_SEARCH) {
      c = search_history(buf, cursor_pos);
      line_len = cursor_pos = strlen(buf);
      history_idx = history_count;
    }

    if (c == KEY_ENTER) {
      print(buf + cursor_pos);
      print_char('\n');
      return;
    } else if (c == KEY_BACKSPACE) {
      if (cursor_pos == 0) continue;
      for (int i = --cursor_pos; i < line_len; i++) buf[i] = buf[i + 1];
      line_len--;
      print_char('\b');
      print(buf + cursor_pos);
      print_char(' ');
      cursor_back(line_len + 1 - cursor_pos);
    } else if (c == KEY_TAB) {
      cursor_pos = complete_word(buf, len, cursor_pos);
      line_len = strlen(buf);
    } else if (c == KEY_HOME) {
      cursor_back(cursor_pos);
      cursor_pos = 0;
    } else if (c == KEY_END) {
      cursor_back(cursor_pos - line_len);
      cursor_pos = line_len;
    } else if (c == KEY_LEFT_ARROW) {
      if (cursor_pos == 0) continue;
      cursor_pos--;
      cursor_back(1);
    } else if (c == KEY_RIGHT_ARROW) {
      if (cursor_pos == line_len) continue;
      cursor_pos++;
      cursor_back(-1);
    } else if (c == KEY_UP_ARROW || c == KEY_DOWN_ARROW) {
      int wanted = history_idx + (c == KEY_UP_ARROW ? -1 : 1);
      if (wanted < 0 || wanted > history_count) continue;
      history_idx = wanted;

      cursor_back(cursor_pos);
      for (int i = 0; i < line_len; i++) print_char(' ');
      cursor_back(line_len);
      strncpy(buf, wanted == history_count ? "" : shell_history[wanted], len - 1);
      buf[len - 1] = '\0';
      line_len = cursor_pos = strlen(buf);
      print(buf);
    } else if (c >= 32 && c < 127 && line_len < (int)len - 1) {
      for (int i = ++line_len; i > cursor_pos; i--) buf[i] = buf[i - 1];
      buf[cursor_pos] = (char)c;
      print(buf + cursor_pos);
      cursor_pos++;
      cursor_back(line_len - cursor_pos);
    }
  }
}

/* --------------------------------------------------------------------------
 * Built-in command handlers
 * -------------------------------------------------------------------------- */

static void cmd_cmds(void) {
  set_color(COLOR_YELLOW, COLOR_BLACK);
  print("Available commands:\n");
  set_color(COLOR_LIGHT_GREY, COLOR_BLACK);
  for (size_t i = 0; i < sizeof(command_list) / sizeof(command_list[0]); i++)
    printf("  %-38s%s\n", command_list[i][0], command_list[i][1]);
  set_color(shell_text_color, COLOR_BLACK);
}

static void cmd_osinfo(void) {
  print("\n");
  set_color(COLOR_CYAN, COLOR_BLACK);
  print("  MiniOS v1.0\n");
  set_color(COLOR_LIGHT_GREY, COLOR_BLACK);
  print("  Built by Ahmed Ali\n");
  print("  Stack: C99 + x86 Assembly, GRUB 2, QEMU\n");
  set_color(shell_text_color, COLOR_BLACK);
}

static void cmd_wrt(const char *arg) {
  print_char('\n');
  print(arg);
  print_char('\n');
}

static void cmd_memo(void) {
  system_info_t info;
  if (get_system(&info) < 0) return;
  printf("\nRAM total : %u KB\nRAM free  : %u KB\nHeap used : %u bytes\n",
         info.ram_kb, info.ram_free_kb, info.heap_bytes);
}

static void cmd_new(const char *arg) {
  if (!arg || *arg == '\0') {
    print("Usage: new [filename]\n");
    return;
  }
  const char *filename = strrchr(arg, '/');
  if (filename) {
    filename++;
  } else {
    filename = arg;
  }
  const char *dot = strchr(filename, '.');
  if (!dot || dot == filename || *(dot + 1) == '\0') {
    print("\nError: Filename must have an extension (e.g., filename.txt)\n");
    return;
  }
  char path[PATH_MAX];
  if (resolve_path(arg, path) < 0) return;
  int result = create_file(path);
  if (result < 0) print_error(path, result);
  else printf("\nCreated: %s\n", path);
}

static void cmd_write(const char *arg) {
  if (!arg || *arg == '\0') {
    print("Usage: write [filename]\n");
    return;
  }
  char path[PATH_MAX];
  if (resolve_path(arg, path) < 0) return;
  print("\nEnter text: ");
  read_line(text_buf, sizeof(text_buf));
  int bytes = strlen(text_buf);
  int result = file_size(path); /* only files that exist already */
  if (result < 0) print_error(path, result);
  else if (save_text(path, text_buf, bytes) == 0)
    printf("Written to %s (%d bytes)\n", path, bytes);
}

static void cmd_see(const char *arg) {
  if (!arg || *arg == '\0') {
    print("Usage: see [filename]\n");
    return;
  }
  char path[PATH_MAX];
  if (resolve_path(arg, path) < 0) return;
  char *text = load_text(path, NULL);
  if (!text) return;
  print_char('\n');
  print(text);
  print_char('\n');
  free(text);
}

static void cmd_laf(void) {
  print("\n");
  list_directory(current_dir, 0);
}

static void cmd_date(void) {
  rtc_time_t t;
  if (get_time(&t) < 0) {
    print("\nError: could not read the clock.\n");
    return;
  }
  settings_t settings;
  char zone[12] = "";
  if (get_settings(&settings) == 0) zone_text(zone, settings.time_zone);
  printf("\nSystem Date: %d-%02d-%02d %02d:%02d:%02d %s\n", t.year,
                  t.month, t.day, t.hour, t.minute, t.second, zone);
}

static void cmd_alive(void) {
  uint32_t secs = (uptime_ms() / 1000);
  uint32_t h = secs / 3600;
  uint32_t m = (secs % 3600) / 60;
  uint32_t s = secs % 60;
  printf("\nUptime: %02d:%02d:%02d\n", h, m, s);
}

/* Parse a signed decimal integer at *s and advance past it.
 * Returns 0 on success, -1 if there is no number or it is out of range. */
static int parse_int(const char **s, int *out) {
  const char *p = skip_spaces(*s);
  int negative = 0;
  int value = 0;

  if (*p == '-' || *p == '+') {
    negative = (*p == '-');
    p++;
  }
  if (*p < '0' || *p > '9') return -1;
  while (*p >= '0' && *p <= '9') {
    if (__builtin_mul_overflow(value, 10, &value) ||
        __builtin_add_overflow(value, *p - '0', &value))
      return -1;
    p++;
  }
  *out = negative ? -value : value;
  *s = p;
  return 0;
}

static void cmd_calc(const char *arg) {
  int n1, n2, result = 0, overflow = 0;
  char op;

  if (parse_int(&arg, &n1) < 0) goto invalid;
  arg = skip_spaces(arg);
  op = *arg;
  if (op != '+' && op != '-' && op != '*' && op != '/') goto invalid;
  arg++;
  if (parse_int(&arg, &n2) < 0) goto invalid;
  if (*skip_spaces(arg) != '\0') goto invalid;

  if (op == '+')
    overflow = __builtin_add_overflow(n1, n2, &result);
  else if (op == '-')
    overflow = __builtin_sub_overflow(n1, n2, &result);
  else if (op == '*')
    overflow = __builtin_mul_overflow(n1, n2, &result);
  else {
    if (n2 == 0) {
      print("\nError: Division by zero.\n");
      return;
    }
    result = n1 / n2; /* parse_int never yields INT_MIN, so this cannot trap */
  }
  if (overflow) {
    print("\nError: Result out of range.\n");
    return;
  }
  printf("\nResult: %d\n", result);
  return;

invalid:
  print("\nError: Invalid expression. Use: calc 5 + 3\n");
}

static void cmd_color(const char *arg) {
  if (strcmp(arg, "red") == 0)
    shell_text_color = COLOR_LIGHT_RED;
  else if (strcmp(arg, "green") == 0)
    shell_text_color = COLOR_LIGHT_GREEN;
  else if (strcmp(arg, "blue") == 0)
    shell_text_color = COLOR_LIGHT_BLUE;
  else if (strcmp(arg, "white") == 0)
    shell_text_color = COLOR_WHITE;
  else if (strcmp(arg, "yellow") == 0)
    shell_text_color = COLOR_YELLOW;
  else if (strcmp(arg, "cyan") == 0)
    shell_text_color = COLOR_LIGHT_CYAN;
  else {
    print("\nUsage: color [red|green|blue|white|yellow|cyan]\n");
    return;
  }
  set_color(shell_text_color, COLOR_BLACK);
  print("\nColor changed.\n");
}

static void cmd_history(const char *arg) {
  if (strcmp(arg, "clear") == 0) {
    int result = delete_file(HISTORY_FILE);
    history_count = 0;
    if (result < 0 && result != ERR_NOT_FOUND) print_error(HISTORY_FILE, result);
    else print("\nHistory cleared.\n");
    return;
  }
  print("\nCommand History:\n");
  for (int i = history_count > HISTORY_SHOWN ? history_count - HISTORY_SHOWN : 0; i < history_count; i++) {
    printf("  [%d] %s\n", i + 1, shell_history[i]);
  }
}

static void cmd_todo(const char *arg) {
  print("\n");
  if (strncmp(arg, "add ", 4) == 0) {
    if (todo_count >= TODO_MAX) {
      print("Todo list is full!\n");
      return;
    }
    const char *text = arg + 4;
    if (*text == '"')
      text++;
    int len = strlen(text);
    if (len > 0 && text[len - 1] == '"')
      len--;
    if (len >= (int)sizeof(todos[0].text)) {
      len = sizeof(todos[0].text) - 1;
      printf("Note: task shortened to %d characters.\n", len);
    }

    todos[todo_count].id = todo_next_id++;
    todos[todo_count].done = 0;
    strncpy(todos[todo_count].text, text, len);
    todos[todo_count].text[len] = '\0';
    todo_count++;
    print("Task added.\n");
  } else if (strcmp(arg, "list") == 0) {
    if (todo_count == 0)
      print("No tasks in your to-do list.\n");
    for (int i = 0; i < todo_count; i++) {
      printf("  [%d] [%c] %s\n", todos[i].id,
                      todos[i].done ? 'x' : ' ', todos[i].text);
    }
  } else if (strncmp(arg, "done ", 5) == 0) {
    int id = atoi(arg + 5);
    for (int i = 0; i < todo_count; i++) {
      if (todos[i].id == id) {
        todos[i].done = 1;
        print("Task marked as done.\n");
        return;
      }
    }
    print("Task ID not found.\n");
  } else if (strcmp(arg, "clear") == 0) {
    todo_count = 0;
    todo_next_id = 1;
    print("Todo list cleared.\n");
  } else {
    print(
        "Usage: todo [add \"text\" | list | done <id> | clear]\n");
  }
}

static void cmd_passgen(const char *arg) {
  int len = 0;
  int numbers_only = 0;
  int alpha_only = 0;

  const char *p = arg;
  while (*p) {
    if (strncmp(p, "number", 6) == 0) {
      numbers_only = 1;
      break;
    }
    if (strncmp(p, "alpha", 5) == 0) {
      alpha_only = 1;
      break;
    }
    p++;
  }

  len = atoi(arg);

  if (len <= 0 || len > 64)
    len = 16; 

  srand(uptime_ms());

  print("\n  Generated: ");
  for (int i = 0; i < len; i++) {
    char c;
    if (numbers_only) {
      c = '0' + (rand() % 10);
    } else if (alpha_only) {
      int r = rand() % 52;
      c = r < 26 ? 'A' + r : 'a' + (r - 26);
    } else {
      c = 33 + (rand() % 94); 
    }
    print_char(c);
  }
  print("\n");
}

static void cmd_notes(const char *arg) {
  print("\n");
  if (strcmp(arg, "new") == 0) {
    print("Title: ");
    char title[32];
    read_line(title, sizeof(title));

    print("Body: ");
    read_line(text_buf, sizeof(text_buf));

    char raw_filename[PATH_MAX];
    strcpy(raw_filename, NOTE_PREFIX);
    strncpy(raw_filename + 5, title, NOTE_TITLE_MAX);
    raw_filename[5 + NOTE_TITLE_MAX] = '\0';
    
    char path[PATH_MAX];
    if (resolve_path(raw_filename, path) < 0) return;

    if (save_text(path, text_buf, strlen(text_buf)) == 0) print("Saved.\n");
  } else if (strcmp(arg, "list") == 0) {
    print("Notes:\n");
    list_directory(current_dir, 1);
  } else if (strncmp(arg, "view ", 5) == 0) {
    char raw_filename[PATH_MAX];
    strcpy(raw_filename, NOTE_PREFIX);

    const char *title = arg + 5;
    if (*title == '"')
      title++;
    int tlen = strlen(title);
    if (tlen > 0 && title[tlen - 1] == '"')
      tlen--;
    if (tlen > NOTE_TITLE_MAX)
      tlen = NOTE_TITLE_MAX; /* same cut-off as "notes new" */

    strncpy(raw_filename + 5, title, tlen);
    raw_filename[5 + tlen] = '\0';

    char path[PATH_MAX];
    if (resolve_path(raw_filename, path) < 0) return;

    if (file_size(path) < 0) {
      print("Note not found.\n");
      return;
    }
    char *text = load_text(path, NULL);
    if (!text) return;
    printf("--- %s ---\n%s\n", raw_filename + 5, text);
    free(text);
  } else {
    print("Usage: notes [new | list | view <title>]\n");
  }
}

static void cmd_del(const char *arg) {
  if (!arg || *arg == '\0') {
    print("Usage: del [filename]\n");
    return;
  }
  char path[PATH_MAX];
  if (resolve_path(arg, path) < 0) return;
  if (is_directory(path)) {
    printf("Error: '%s' is a directory. Use deld.\n", path);
    return;
  }
  int result = delete_file(path);
  if (result < 0) print_error(path, result);
  else printf("Deleted: %s\n", path);
}

static void fm_pause(void) {
  print("\n  Press any key to return...");
  read_key();
}

/* Ask for a filename and resolve it. Returns 0 on success, -1 on error. */
static int fm_ask_path(char *path) {
  char name[PATH_MAX];
  print("\n  Enter filename: ");
  read_line(name, sizeof(name));
  if (name[0] == '\0') {
    print("  Error: no filename given.\n");
    return -1;
  }
  return resolve_path(name, path);
}

static void cmd_fm(void) {
  hold_output(1);
  while (1) {
    clear_screen();
    set_color(COLOR_LIGHT_CYAN, COLOR_BLACK);
    print("  === MiniOS File Manager ===\n");
    set_color(shell_text_color, COLOR_BLACK);

    print("  Files:\n");
    list_directory(current_dir, 0);

    set_color(COLOR_YELLOW, COLOR_BLACK);
    print("\n  [C]reate  [R]ead  [D]elete  [Q]uit\n  > ");

    char path[PATH_MAX];
    int c = read_key();
    if (c < 0 || c == 'q' || c == 'Q')
      break;
    if (c == 'c' || c == 'C') {
      print_char('C');
      int result = fm_ask_path(path);
      if (result == 0) {
        result = create_file(path);
        if (result < 0) print_error(path, result);
      }
      if (result < 0) {
        fm_pause();
        continue;
      }
      print("  Enter text: ");
      read_line(text_buf, sizeof(text_buf));
      if (save_text(path, text_buf, strlen(text_buf)) < 0) fm_pause();
    } else if (c == 'r' || c == 'R') {
      print_char('R');
      if (fm_ask_path(path) == 0) {
        char *text = load_text(path, NULL);
        if (text)
          printf("\n  --- %s ---\n  %s\n  ------------", path, text);
        free(text);
      }
      fm_pause();
    } else if (c == 'd' || c == 'D') {
      print_char('D');
      if (fm_ask_path(path) == 0)
        cmd_del(path);
      fm_pause();
    }
  }
  clear_screen();
  hold_output(0);
}

static void cmd_cpy(const char *arg) {
  char src[INPUT_MAX], dst[INPUT_MAX];
  char path_src[PATH_MAX], path_dst[PATH_MAX];
  if (split_two(arg, src, dst) < 0) {
    print("Usage: cpy [src] [dst]\n");
    return;
  }
  if (resolve_path(src, path_src) < 0) return;
  if (resolve_path(dst, path_dst) < 0) return;
  int result = copy_file(path_src, path_dst);
  if (result < 0) {
    print_error(result == ERR_EXISTS ? path_dst : path_src, result);
    return;
  }
  printf("Copied: %s -> %s\n", path_src, path_dst);
}

static void cmd_mov(const char *arg) {
  char src[INPUT_MAX], dst[INPUT_MAX];
  char path_src[PATH_MAX], path_dir[PATH_MAX], path_dst[PATH_MAX];
  if (split_two(arg, src, dst) < 0) {
    print("Usage: mov [src] [dst_dir]\n");
    return;
  }
  if (resolve_path(src, path_src) < 0) return;
  if (resolve_path(dst, path_dir) < 0) return;
  if (!is_directory(path_dir)) {
    printf("Error: Destination directory '%s' does not exist.\n", path_dir);
    return;
  }
  if (path_resolve(path_dir, strrchr(path_src, '/') + 1, path_dst) < 0) {
    printf("Error: path too long (max %d chars).\n", PATH_MAX - 1);
    return;
  }
  if (move(path_src, path_dst) < 0) return;
  printf("Moved: %s -> %s\n", path_src, path_dst);
}

static void cmd_rename(const char *arg) {
  char src[INPUT_MAX], dst[INPUT_MAX];
  char path_src[PATH_MAX], path_dst[PATH_MAX];
  if (split_two(arg, src, dst) < 0) {
    print("Usage: rename [src] [new_name]\n");
    return;
  }
  if (resolve_path(src, path_src) < 0) return;
  if (resolve_path(dst, path_dst) < 0) return;
  if (move(path_src, path_dst) < 0) return;
  printf("Renamed: %s -> %s\n", path_src, path_dst);
}

static void cmd_look(const char *arg) {
  if (!arg || *arg == '\0') {
    print("Usage: look [name]\n");
    return;
  }
  char path[PATH_MAX];
  if (resolve_path(arg, path) < 0) return;
  if (file_size(path) >= 0) {
    printf("Found: %s\n", path);
  } else {
    printf("Not found: %s\n", path);
  }
}

static void cmd_wdir(void) {
  printf("%s\n", current_dir);
}

static void cmd_goto(const char *arg) {
  char new_dir[PATH_MAX];
  if (resolve_path(*arg ? arg : "/root", new_dir) < 0) return;
  if (go_to_directory(new_dir) < 0) {
    printf("Error: Directory '%s' does not exist.\n", new_dir);
    return;
  }
  strcpy(current_dir, new_dir);
  printf("Moved to: %s\n", current_dir);
}

static void cmd_mkd(const char *arg) {
  if (!arg || *arg == '\0') {
    print("Usage: mkd [dir]\n");
    return;
  }
  char path[PATH_MAX];
  if (resolve_path(arg, path) < 0) return;
  int result = make_directory(path);
  if (result < 0) print_error(path, result);
  else printf("Directory created: %s\n", path);
}

static void cmd_deld(const char *arg) {
  if (!arg || *arg == '\0') {
    print("Usage: deld [dir]\n");
    return;
  }
  char path[PATH_MAX];
  if (resolve_path(arg, path) < 0) return;
  if (!is_directory(path)) {
    printf("Error: directory '%s' not found.\n", path);
    return;
  }
  if (same_path(path, "/") || same_path(path, "/root") || same_path(path, "/desktop")) {
    printf("Error: '%s' is a system directory.\n", path);
    return;
  }
  if (same_path(path, current_dir)) {
    print("Error: cannot delete the current directory.\n");
    return;
  }
  int result = delete_file(path);
  if (result < 0) print_error(path, result);
  else printf("Directory deleted: %s\n", path);
}

static void cmd_dtree(void) {
  char last[MAX_DEPTH];
  set_color(COLOR_LIGHT_BLUE, COLOR_BLACK);
  printf("%s\n", current_dir);
  set_color(shell_text_color, COLOR_BLACK);
  print_tree(current_dir, 0, last);
}

/* Tell how a program ended, if there is something to tell */
static void report(int id, const task_result_t *result, int background) {
  const char *how = result->end == TASK_STOPPED ? "stopped"
                  : result->end == TASK_CRASHED ? "crashed" : "finished";
  if (background) {
    start_of_line();
    printf("[%d] %s %s.\n", id, result->name, how);
  } else if (result->end == TASK_STOPPED) {
    start_of_line();
    printf("%s stopped.\n", result->name);
  } else if (result->end == TASK_FINISHED && result->code != 0) {
    start_of_line();
    printf("%s ended with code %d.\n", result->name, result->code);
  }
}

/* Report background programs that have ended */
static void clean_up(void) {
  task_result_t result;
  int id;
  while ((id = collect(&result)) > 0) report(id, &result, 1);
}

/* Start `line` ("name arguments", optionally ending in "&"). Names without a
 * '/' are looked up in /bin. Returns -1 if there is no such program. */
static int run_program(const char *line) {
  char command[INPUT_MAX], name[INPUT_MAX], path[PATH_MAX];
  strcpy(command, line);

  int len = strlen(command);
  int background = len > 0 && command[len - 1] == '&';
  if (background) command[len - 1] = '\0';

  int n = 0;
  while (command[n] && command[n] != ' ') n++;
  memcpy(name, command, n);
  name[n] = '\0';
  const char *dir = strchr(name, '/') ? current_dir : "/bin";
  if (n == 0 || path_resolve(dir, name, path) < 0) return -1;

  int id = start_program(path, command);
  if (id == ERR_NOT_FOUND) return -1;
  if (id < 0) {
    printf("Error: cannot run '%s': %s.\n", path, error_text(id));
  } else if (background) {
    printf("[%d] %s started.\n", id, name);
  } else {
    task_result_t result;
    if (wait_for(id, &result) == 0) report(id, &result, 0);
    set_color(shell_text_color, COLOR_BLACK);
  }
  return 0;
}

static void cmd_run(const char *arg) {
  if (*arg == '\0') {
    print("Usage: run [program] [arguments] [&]\nPrograms:\n");
    list_directory("/bin", 0);
  } else if (run_program(arg) < 0) {
    print("Error: program not found. Type 'run' for a list.\n");
  }
}

static void cmd_kill(const char *arg) {
  int id;
  if (parse_int(&arg, &id) < 0) {
    print("Usage: kill [id]   (see 'tasks')\n");
  } else if (kill(id) < 0) {
    printf("Error: no program with id %d.\n", id);
  }
}

static void cmd_tasks(void) {
  static const char *const status[] = {"ready", "waiting", "sleeping", "ended"};
  task_info_t tasks[32];
  int count = list_tasks(tasks, 32);
  for (int i = 0; i < count && i < 32; i++)
    printf("  [%d] %-24s %s\n", tasks[i].id, tasks[i].name,
           tasks[i].id == my_id() ? "running" : status[tasks[i].status]);
}

static void cmd_whoiam(void) {
  print("root\n");
}

/* `command` is the one that does it without asking */
static void warn_about_unsaved(int result, const char *command) {
  if (result != ERR_UNSAVED) return;
  printf("Stopped: a program has unsaved work. Save it first,\n"
         "or lose it with '%s now'.\n", command);
}

static void cmd_rst(const char *arg) {
  print("Restarting OS...\n");
  warn_about_unsaved(restart(arg && strcmp(arg, "now") == 0), "rst");
}

static void cmd_bye(const char *arg) {
  print("Shutting down MiniOS... Goodbye.\n");
  warn_about_unsaved(power_off(arg && strcmp(arg, "now") == 0), "bye");
}

static void cmd_disk(void) {
  system_info_t info;
  if (get_system(&info) < 0) return;
  printf("Storage : %s\nSize    : %u KB\nFree    : %u KB\nItems   : %d\n",
         info.storage, info.disk_kb, info.disk_free_kb, count_below("/"));
}

/* Files and directories below the current one with this text in their name */
static void cmd_find(const char *arg) {
  file_info_t *found;
  if (!arg || *arg == '\0') {
    print("Usage: find [part of a name]\n");
    return;
  }
  int count = find_files(current_dir, arg, FIND_MAX, &found);
  if (count < 0) {
    print_error(current_dir, count);
    return;
  }
  for (int i = 0; i < count; i++) printf("  %s%s\n", found[i].name, found[i].is_dir ? "/" : "");
  if (count == 0) print("Nothing found.\n");
  if (count == FIND_MAX) printf("Only the first %d are shown.\n", FIND_MAX);
  free(found);
}

static void cmd_open(const char *arg) {
  char path[PATH_MAX];
  if (!arg || *arg == '\0') {
    print("Usage: open [name]\n");
    return;
  }
  if (resolve_path(arg, path) < 0) return;
  int result = open_path(path);
  if (result < 0) print_error(path, result);
}

static void cmd_hunt(const char *arg) {
  char file[INPUT_MAX], word[INPUT_MAX], path[PATH_MAX];
  if (split_two(arg, file, word) < 0) {
    print("Usage: hunt [file] [word]\n");
    return;
  }
  if (resolve_path(file, path) < 0) return;
  char *buf = load_text(path, NULL);
  if (!buf) return;
  int line = 1;
  char *p = buf;
  char *start = buf;
  while (*p) {
    if (*p == '\n') {
      *p = '\0';
      if (mini_strstr(start, word)) {
        printf("Line %d: \"%s\"\n", line, start);
      }
      *p = '\n';
      start = p + 1;
      line++;
    }
    p++;
  }
  if (mini_strstr(start, word)) {
    printf("Line %d: \"%s\"\n", line, start);
  }
  free(buf);
}

static void cmd_cnt(const char *arg) {
  if (!arg || *arg == '\0') {
    print("Usage: cnt [file]\n");
    return;
  }
  char path[PATH_MAX];
  if (resolve_path(arg, path) < 0) return;
  int bytes;
  char *buf = load_text(path, &bytes);
  if (!buf) return;
  int lines = 0, words = 0;
  int in_word = 0;
  for (int i = 0; i < bytes; i++) {
    if (buf[i] == '\n') lines++;
    if (buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\t') {
      in_word = 0;
    } else if (!in_word) {
      in_word = 1;
      words++;
    }
  }
  if (bytes > 0 && buf[bytes-1] != '\n') lines++;
  printf("Lines : %d\nWords : %d\nBytes : %d\n", lines, words, bytes);
  free(buf);
}

static void cmd_top(const char *arg) {
  char file[INPUT_MAX], number[INPUT_MAX], path[PATH_MAX];
  int count = 10;
  if (*arg == '\0') {
    print("Usage: top [file] [n]\n");
    return;
  }
  if (split_two(arg, file, number) == 0) count = atoi(number);
  else strcpy(file, arg);

  if (resolve_path(file, path) < 0) return;
  char *buf = load_text(path, NULL);
  if (!buf) return;
  int line = 1;
  char *p = buf;
  char *start = buf;
  while (*p && line <= count) {
    if (*p == '\n') {
      *p = '\0';
      printf("Line %d: %s\n", line, start);
      *p = '\n';
      start = p + 1;
      line++;
    }
    p++;
  }
  if (*start && line <= count) {
    printf("Line %d: %s\n", line, start);
  }
  free(buf);
}

static void cmd_btm(const char *arg) {
  char file[INPUT_MAX], number[INPUT_MAX], path[PATH_MAX];
  int count = 10;
  if (*arg == '\0') {
    print("Usage: btm [file] [n]\n");
    return;
  }
  if (split_two(arg, file, number) == 0) count = atoi(number);
  else strcpy(file, arg);

  if (resolve_path(file, path) < 0) return;
  char *buf = load_text(path, NULL);
  if (!buf) return;
  int total_lines = 0;
  char *p = buf;
  while (*p) {
    if (*p == '\n') {
      total_lines++;
    }
    p++;
  }
  if (p > buf && *(p - 1) != '\n') {
    total_lines++;
  }
  
  int start_line = total_lines - count + 1;
  if (start_line < 1) {
    start_line = 1;
  }
  
  int current_line = 1;
  p = buf;
  char *line_start = buf;
  while (*p) {
    if (*p == '\n') {
      *p = '\0';
      if (current_line >= start_line) {
        printf("Line %d: %s\n", current_line, line_start);
      }
      *p = '\n';
      line_start = p + 1;
      current_line++;
    }
    p++;
  }
  if (*line_start && current_line >= start_line) {
    printf("Line %d: %s\n", current_line, line_start);
  }
  free(buf);
}

static void cmd_flip(void) {
  srand(uptime_ms());
  if (rand() % 2 == 0) print("Heads!\n");
  else print("Tails!\n");
}

static void cmd_dice(void) {
  srand(uptime_ms());
  printf("You rolled: %d\n", (rand() % 6) + 1);
}

static void cmd_splash(void) {
  set_color(COLOR_LIGHT_CYAN, COLOR_BLACK);
  print("\n  === Welcome to MiniOS ===\n\n");
  set_color(shell_text_color, COLOR_BLACK);
}

static void cmd_ver(void) {
  print("MiniOS v1.0\n");
}

static void cmd_ref(const char *arg) {
  if (!arg || *arg == '\0') {
    print("Usage: ref [cmd]\n");
    return;
  }
  if (strcmp(arg, "new") == 0) {
    print("  new [file] -- Create empty file\n  Example: new notes.txt\n");
  } else if (strcmp(arg, "see") == 0) {
    print("  see [file] -- Display file contents\n  Example: see notes.txt\n");
  } else if (strcmp(arg, "del") == 0) {
    print("  del [file] -- permanently deletes a file\n  Example: del notes.txt\n");
  } else if (strcmp(arg, "cpy") == 0) {
    print("  cpy [src] [dst] -- Copy a file\n  Example: cpy notes.txt backup.txt\n");
  } else if (strcmp(arg, "mov") == 0) {
    print("  mov [src] [dir] -- Move a file into a directory\n  Example: mov notes.txt docs\n");
  } else if (strcmp(arg, "rename") == 0) {
    print("  rename [src] [new_name] -- Rename a file\n  Example: rename old.txt new.txt\n");
  } else if (strcmp(arg, "look") == 0) {
    print("  look [name] -- Search for a file\n  Example: look todo\n");
  } else if (strcmp(arg, "laf") == 0) {
    print("  laf -- List files\n  Example: laf\n");
  } else if (strcmp(arg, "wdir") == 0) {
    print("  wdir -- Show current directory\n  Example: wdir\n");
  } else if (strcmp(arg, "goto") == 0) {
    print("  goto [dir] -- Change directory\n  Example: goto docs\n");
  } else if (strcmp(arg, "mkd") == 0) {
    print("  mkd [dir] -- Create directory\n  Example: mkd projects\n");
  } else if (strcmp(arg, "deld") == 0) {
    print("  deld [dir] -- Delete directory\n  Example: deld projects\n");
  } else if (strcmp(arg, "dtree") == 0) {
    print("  dtree -- Show directory tree\n  Example: dtree\n");
  } else if (strcmp(arg, "run") == 0) {
    print("  run [program] [&] -- Run a program from /bin; Ctrl+C stops it.\n"
                         "  With & it runs in the background. 'run' alone lists programs.\n"
                         "  Example: run counter 5 &\n");
  } else if (strcmp(arg, "tasks") == 0) {
    print("  tasks -- List running programs\n  Example: tasks\n");
  } else if (strcmp(arg, "kill") == 0) {
    print("  kill [id] -- Stop a program\n  Example: kill 1\n");
  } else if (strcmp(arg, "cls") == 0) {
    print("  cls -- Clear screen\n  Example: cls\n");
  } else if (strcmp(arg, "wrt") == 0) {
    print("  wrt [text] -- Print text\n  Example: wrt Hello from MiniOS\n");
  } else if (strcmp(arg, "osinfo") == 0) {
    print("  osinfo -- OS name and version\n  Example: osinfo\n");
  } else if (strcmp(arg, "alive") == 0 || strcmp(arg, "uptime") == 0) {
    print("  alive / uptime -- Uptime since boot\n  Example: uptime\n");
  } else if (strcmp(arg, "whoiam") == 0) {
    print("  whoiam -- Current user\n  Example: whoiam\n");
  } else if (strcmp(arg, "rst") == 0) {
    print("  rst [now] -- Restart OS; 'now': even if work is not saved\n  Example: rst\n");
  } else if (strcmp(arg, "exit") == 0) {
    print("  exit -- Close this shell\n  Example: exit\n");
  } else if (strcmp(arg, "bye") == 0) {
    print("  bye [now] -- Power off; 'now': even if work is not saved\n  Example: bye\n");
  } else if (strcmp(arg, "memo") == 0) {
    print("  memo -- Memory stats\n  Example: memo\n");
  } else if (strcmp(arg, "disk") == 0) {
    print("  disk -- Filesystem stats\n  Example: disk\n");
  } else if (strcmp(arg, "hunt") == 0) {
    print("  hunt [file] [word] -- Search in file\n  Example: hunt notes.txt meeting\n");
  } else if (strcmp(arg, "find") == 0) {
    print("  find [name] -- Search for files here and in all folders below\n  Example: find .txt\n");
  } else if (strcmp(arg, "open") == 0) {
    print("  open [name] -- Open a file, program or folder in its window\n  Example: open notes.txt\n");
  } else if (strcmp(arg, "cnt") == 0) {
    print("  cnt [file] -- Count words/lines\n  Example: cnt notes.txt\n");
  } else if (strcmp(arg, "top") == 0) {
    print("  top [file] [n] -- First N lines\n  Example: top notes.txt 3\n");
  } else if (strcmp(arg, "btm") == 0) {
    print("  btm [file] [n] -- Last N lines\n  Example: btm notes.txt 3\n");
  } else if (strcmp(arg, "todo") == 0) {
    print("  todo -- To-do list manager\n  Example: todo\n");
  } else if (strcmp(arg, "calc") == 0) {
    print("  calc -- Calculator\n  Example: calc\n");
  } else if (strcmp(arg, "passgen") == 0) {
    print("  passgen [n] -- Password generator\n  Example: passgen 16\n");
  } else if (strcmp(arg, "flip") == 0) {
    print("  flip -- Flip a coin\n  Example: flip\n");
  } else if (strcmp(arg, "dice") == 0) {
    print("  dice -- Roll a dice\n  Example: dice\n");
  } else if (strcmp(arg, "color") == 0) {
    print("  color [name] -- Change text colour\n  Example: color green\n");
  } else if (strcmp(arg, "splash") == 0) {
    print("  splash -- Show boot screen\n  Example: splash\n");
  } else if (strcmp(arg, "ver") == 0) {
    print("  ver -- Version info\n  Example: ver\n");
  } else if (strcmp(arg, "ref") == 0) {
    print("  ref [cmd] -- Help for a command\n  Example: ref del\n");
  } else if (strcmp(arg, "cmds") == 0) {
    print("  cmds -- List all commands\n  Example: cmds\n");
  } else {
    printf("  %s -- see 'cmds' for a full list of commands.\n", arg);
  }
}

static void cmd_sysinfo(void) {
  uint32_t secs = (uptime_ms() / 1000);
  uint32_t h = secs / 3600;
  uint32_t m = (secs % 3600) / 60;
  uint32_t s = secs % 60;

  set_color(COLOR_LIGHT_CYAN, COLOR_BLACK);
  print("\n  ================================\n");
  print("  MiniOS v1.0 - by Ahmed Ali\n");
  print("  ================================\n");
  set_color(shell_text_color, COLOR_BLACK);

  printf("  Files stored: %d\n", count_below("/"));
  system_info_t info;
  if (get_system(&info) == 0)
    printf("  RAM free    : %u of %u KB\n", info.ram_free_kb, info.ram_kb);
  printf("  Uptime      : %02d:%02d:%02d\n", h, m, s);
  printf("  Commands run: %d\n", total_commands_run);

  set_color(COLOR_LIGHT_CYAN, COLOR_BLACK);
  print("  ================================\n");
  set_color(shell_text_color, COLOR_BLACK);
}

/* --------------------------------------------------------------------------
 * Running a line and main loop
 * -------------------------------------------------------------------------- */
static void add_to_history(const char *line) {
  if (history_count < HISTORY_MAX) {
    strncpy(shell_history[history_count], line, INPUT_MAX - 1);
    shell_history[history_count][INPUT_MAX - 1] = '\0';
    history_count++;
  } else {
    for (int i = 1; i < HISTORY_MAX; i++) {
      strcpy(shell_history[i - 1], shell_history[i]);
    }
    strncpy(shell_history[HISTORY_MAX - 1], line, INPUT_MAX - 1);
    shell_history[HISTORY_MAX - 1][INPUT_MAX - 1] = '\0';
  }
}

/* All shells add to the same file, and each reads it when it starts. Nobody has to
 * know if that fails, e.g. because the disk is full. */
static void save_to_history(const char *line) {
  char   text[INPUT_MAX + 1];
  size_t length = strlen(line);
  memcpy(text, line, length);
  text[length] = '\n';
  if (append_file(HISTORY_FILE, text, length + 1, 0) == ERR_NOT_FOUND)
    write_file(HISTORY_FILE, text, length + 1);
}

static void load_history(void) {
  char *text;
  int   size = load_file(HISTORY_FILE, &text), length = 0;
  if (size < 0) return;
  char line[INPUT_MAX];
  for (int i = 0; i <= size; i++) {
    char c = i < size ? text[i] : '\n';
    if (c == '\n') {
      line[length] = '\0';
      if (length) add_to_history(line);
      length = 0;
    } else if (c >= 32 && c < 127 && length < INPUT_MAX - 1) {
      line[length++] = c;
    }
  }
  free(text);
  if (size <= HISTORY_FILE_MAX) return;
  text = malloc(sizeof(shell_history));
  if (!text) return;
  length = 0;
  for (int i = 0; i < history_count; i++) {
    int more = strlen(shell_history[i]);
    memcpy(text + length, shell_history[i], (size_t)more);
    length += more;
    text[length++] = '\n';
  }
  write_file(HISTORY_FILE, text, (size_t)length);
  free(text);
}

/* Returns 1 if the shell should end */
static int run_line(const char *line) {
  add_to_history(line);
  total_commands_run++;

  char cmd[64];
  const char *arg = "";
  const char *space = strchr(line, ' ');
  if (space) {
    size_t cmd_len = (size_t)(space - line);
    if (cmd_len >= sizeof(cmd))
      cmd_len = sizeof(cmd) - 1;
    strncpy(cmd, line, cmd_len);
    cmd[cmd_len] = '\0';
    arg = skip_spaces(space + 1);
  } else {
    strncpy(cmd, line, sizeof(cmd) - 1);
    cmd[sizeof(cmd) - 1] = '\0';
  }

  /* Dispatch */
  if (strcmp(cmd, "cmds") == 0) cmd_cmds();
  else if (strcmp(cmd, "osinfo") == 0) cmd_osinfo();
  else if (strcmp(cmd, "cls") == 0) clear_screen();
  else if (strcmp(cmd, "wrt") == 0) cmd_wrt(arg);
  else if (strcmp(cmd, "memo") == 0) cmd_memo();
  else if (strcmp(cmd, "new") == 0) cmd_new(arg);
  else if (strcmp(cmd, "write") == 0) cmd_write(arg);
  else if (strcmp(cmd, "see") == 0) cmd_see(arg);
  else if (strcmp(cmd, "laf") == 0) cmd_laf();
  else if (strcmp(cmd, "date") == 0) cmd_date();
  else if (strcmp(cmd, "alive") == 0 || strcmp(cmd, "uptime") == 0) cmd_alive();
  else if (strcmp(cmd, "calc") == 0) cmd_calc(arg);
  else if (strcmp(cmd, "color") == 0) cmd_color(arg);
  else if (strcmp(cmd, "history") == 0) cmd_history(arg);
  else if (strcmp(cmd, "todo") == 0) cmd_todo(arg);
  else if (strcmp(cmd, "passgen") == 0) cmd_passgen(arg);
  else if (strcmp(cmd, "notes") == 0) cmd_notes(arg);
  else if (strcmp(cmd, "fm") == 0) cmd_fm();
  else if (strcmp(cmd, "sysinfo") == 0) cmd_sysinfo();
  else if (strcmp(cmd, "del") == 0) cmd_del(arg);
  else if (strcmp(cmd, "cpy") == 0) cmd_cpy(arg);
  else if (strcmp(cmd, "mov") == 0) cmd_mov(arg);
  else if (strcmp(cmd, "rename") == 0) cmd_rename(arg);
  else if (strcmp(cmd, "look") == 0) cmd_look(arg);
  else if (strcmp(cmd, "wdir") == 0) cmd_wdir();
  else if (strcmp(cmd, "goto") == 0) cmd_goto(arg);
  else if (strcmp(cmd, "mkd") == 0) cmd_mkd(arg);
  else if (strcmp(cmd, "deld") == 0) cmd_deld(arg);
  else if (strcmp(cmd, "dtree") == 0) cmd_dtree();
  else if (strcmp(cmd, "whoiam") == 0) cmd_whoiam();
  else if (strcmp(cmd, "rst") == 0) cmd_rst(arg);
  else if (strcmp(cmd, "bye") == 0) cmd_bye(arg);
  else if (strcmp(cmd, "disk") == 0) cmd_disk();
  else if (strcmp(cmd, "hunt") == 0) cmd_hunt(arg);
  else if (strcmp(cmd, "find") == 0) cmd_find(arg);
  else if (strcmp(cmd, "open") == 0) cmd_open(arg);
  else if (strcmp(cmd, "cnt") == 0) cmd_cnt(arg);
  else if (strcmp(cmd, "top") == 0) cmd_top(arg);
  else if (strcmp(cmd, "btm") == 0) cmd_btm(arg);
  else if (strcmp(cmd, "flip") == 0) cmd_flip();
  else if (strcmp(cmd, "dice") == 0) cmd_dice();
  else if (strcmp(cmd, "splash") == 0) cmd_splash();
  else if (strcmp(cmd, "ver") == 0) cmd_ver();
  else if (strcmp(cmd, "ref") == 0) cmd_ref(arg);
  else if (strcmp(cmd, "run") == 0) cmd_run(arg);
  else if (strcmp(cmd, "tasks") == 0) cmd_tasks();
  else if (strcmp(cmd, "kill") == 0) cmd_kill(arg);
  else if (strcmp(cmd, "exit") == 0) return 1;
  else if (run_program(line) < 0) {
    set_color(COLOR_LIGHT_RED, COLOR_BLACK);
    printf("\nUnknown command: '%s'\n", cmd);
    print("Type 'cmds' for a list of commands.\n");
    set_color(shell_text_color, COLOR_BLACK);
  }
  return 0;
}

/* Take away spaces at both ends */
static const char *trim(char *line) {
  for (int n = strlen(line); n > 0 && line[n - 1] == ' '; n--) line[n - 1] = '\0';
  return skip_spaces(line);
}

/* shell [command] — the command is run first, as if it had been typed */
int main(int argc, char **argv) {
  set_color(shell_text_color, COLOR_BLACK);
  input_buf[0] = '\0';
  load_history();
  for (int i = 1; i < argc && strlen(input_buf) + strlen(argv[i]) + 2 < INPUT_MAX; i++) {
    if (i > 1) strcat(input_buf, " ");
    strcat(input_buf, argv[i]);
  }
  if (input_buf[0]) {
    print_prompt();
    printf("%s\n", input_buf);
    if (run_line(input_buf)) return 0;
  }

  while (1) {
    clean_up();
    print_prompt();
    shell_readline(input_buf, INPUT_MAX);
    clean_up();
    const char *line = trim(input_buf);
    if (!*line) continue;
    if (strcmp(line, "history clear") != 0) save_to_history(line);
    if (run_line(line)) return 0;
  }
}
