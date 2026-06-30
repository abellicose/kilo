// IDEA: Project Name: Kiro -> Cool ass name
/* ======================================
 * File: kilo.c
 * Date: 2026-06-27
 * Creator: Osama
 * Notice: (C) Copyright 2026 By Osama. All Rights Reserved
 * ====================================== */

#define _DEFAULT_SOURCE
#define _BSD_SOURCE
#define _GNU_SOURCE

#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <ctype.h>
#include <stdlib.h>
#include <unistd.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <time.h>
#include <string.h>
#include <stdarg.h>

#define KILO_TAB_STOP 8
#define KILO_VERSION "0.0.1"
#define KILO_QUIT_TIMES 3

#define CTRL_KEY(c) ((c) & 0x1f)

enum editorKey {
  BACKSPACE = 127,    
  ARROW_LEFT = 1000,
  ARROW_RIGHT,
  ARROW_UP,
  ARROW_DOWN,
  DEL_KEY,
  HOME_KEY,
  END_KEY,
  PAGE_UP,
  PAGE_DOWN
};

typedef struct erow {
    int size;
    char *chars;
    int rsize;
    char *render;
} erow;

struct editor_config {
    int cx, cy;
    int rx;
    int screenrows;
    int screencols;
    int numrows;
    int rowoffset;
    int coloffset;
    erow *row;
    int dirty;
    char *filename;
    char statusmsg[80];
    time_t statusmsg_time;

    struct termios orig_termios;
};

struct editor_config E;

// Prototypes

void editor_insert_newline();
char* editor_prompt(char *prompt);
void editor_del_char();
void editor_insert_char(int c);
char* editor_rows_to_string(int *buflen);
void editor_set_status_message(const char* fmt, ...);

void die(const char* s) {
    write(STDOUT_FILENO, "\x1b[2J", 4);
    write(STDOUT_FILENO, "\x1b[H", 3);
    perror(s);
    exit(1);
}

void disableRawMode() {
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &E.orig_termios) == -1)
        die("tcsetattr");
}

void enable_raw_mode() {
    if (tcgetattr(STDIN_FILENO, &E.orig_termios) == -1)
        die("tcgetattr");
    atexit(disableRawMode);

    struct termios raw = E.orig_termios;
    raw.c_oflag &= ~(OPOST);
    raw.c_iflag &= ~(IXON | ICRNL | BRKINT | INPCK | ISTRIP);
    raw.c_lflag &= ~(ECHO | ICANON | ISIG | IEXTEN);
    raw.c_cflag |=  (CS8);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 1;

    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1)
        die("tcsetattr");
}

// find

void editor_find() {
    char *query = editor_prompt("Search: %s (ESC to cancel)");
    if (query == NULL) return;
    int i;
    for (i = 0; i < E.numrows; ++i) {
        erow *row = &E.row[i];
        char *match = strstr(row->chars, query);
        if (match) {
            E.cy = i;
            E.cx = match - row->chars;
            E.rowoffset = E.numrows;
            break;
        }
    }

    free(query);
}

// terminal
int editor_read_key() {
    int nread;
    char c;
    while ((nread = read(STDIN_FILENO, &c, 1)) != 1) {
        if (nread == -1 && errno != EAGAIN) die("read");
    }

    if (c == '\x1b') {
        char seq[3];

        if (read(STDIN_FILENO, &seq[0], 1) != 1) return c;
        if (read(STDIN_FILENO, &seq[1], 1) != 1) return c;

        if (seq[0] != '[') {
            if (seq[0] == 'O') { // the letter o O
                switch(seq[1]) {
                    case 'H': return HOME_KEY;
                    case 'F': return END_KEY;
                }
            }
        }

        if (seq[1] >= '0' && seq[1] <= '9') {
            if (read(STDIN_FILENO, &seq[2], 1) != 1) return c;
            if (seq[2] != '~') return c;
            switch(seq[1]) {
                case '1': 
                case '7': 
                    return HOME_KEY;
                case '4': 
                case '8': 
                    return END_KEY;
                case '3':
                    return DEL_KEY;
                case '5': return PAGE_UP;
                case '6': return PAGE_DOWN;
            }

        } else {
            switch(seq[1]) {
                case 'A': return ARROW_UP;
                case 'B': return ARROW_DOWN;
                case 'C': return ARROW_RIGHT;
                case 'D': return ARROW_LEFT;
                case 'H': return HOME_KEY;
                case 'F': return END_KEY;
            }
        }
    }
    return c;
}

int get_cursor_position(int *rows, int *cols) {
    char buf[32];
    unsigned int i = 0;

    if (write(STDOUT_FILENO, "\x1b[6n", 4) != 4) return -1;

    while (i < sizeof(buf) - 1) {
        if (read(STDIN_FILENO, &buf[i], 1) != 1) break;
        if (buf[i] == 'R') break;
        i++;
    }
    buf[i] = '\0';
    printf("\r\n&buf[1]: %s\r\n", &buf[1]);

    if (buf[0] != '\x1b' || buf[1] != '[') return -1;
    if (sscanf(&buf[2], "%d;%d", rows, cols) != 2) return -1;

    return 0;
}

int getWindowSize(int *rows, int *cols) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1 || ws.ws_col == 0) {
        if (write(STDOUT_FILENO, "\x1b[999C\x1b[999B", 12) != 12) return -1;
        editor_read_key();
        return get_cursor_position(rows, cols);
    } else {
        *rows = ws.ws_row;
        *cols = ws.ws_col;
        return 0;
    }
}

// File io

void editor_save() {
    if (E.filename == NULL) {
        E.filename = editor_prompt("Save as: %s");
        if (E.filename == NULL) {
            editor_set_status_message("Save aborted!");
            return;
        }
    }

    int len;
    char *buf = editor_rows_to_string(&len);

    int fd = open(E.filename, O_RDWR | O_CREAT, 0644);
    if (fd != -1) {
        if (ftruncate(fd, len) != -1) {
            if (write(fd, buf, len) == len) {
                close(fd);
                free(buf);
                E.dirty = 0;
                editor_set_status_message("%d bytes written to disk", len);
                return;
            }
        }
        close(fd);
    }
    free(buf);
    editor_set_status_message("Can't save! I/O error: %s", strerror(errno));
}

char* editor_rows_to_string(int *buflen) {
    int totalLen = 0;
    int i = 0;
    for (i = 0; i < E.numrows; ++i) {
        totalLen += E.row[i].size + 1;
    }
    *buflen = totalLen;

    char *buffer = malloc(totalLen);
    char *p = buffer;
    for (i = 0; i < E.numrows; ++i) {
        memcpy(p, E.row[i].chars, E.row[i].size);
        p += E.row[i].size;
        *p = '\n';
        p++;
    }

    return buffer;
}

void editor_insert_row(int at, char *s, size_t len) {
    if (at < 0 || at > E.numrows) return;

    E.row = realloc(E.row, sizeof(erow) * (E.numrows + 1));
    memmove(&E.row[at + 1], &E.row[at], sizeof(erow) * (E.numrows - at));

    erow *row = &E.row[at];
    row->size = len;
    row->chars = malloc(len + 1);
    memcpy(row->chars, s, len);
    row->chars[len] = '\0';

    size_t i;
    int tabs = 0;
    for (i = 0; i < len; i++) {
        if (row->chars[i] == '\t')
            tabs++;
    }

    row->render = malloc(len + tabs * (KILO_TAB_STOP - 1) + 1);
    int idx = 0;
    for (i = 0; i < len; ++i) {
        if (row->chars[i] == '\t') {
            row->render[idx++] = ' ';
            while (idx % 8 != 0) row->render[idx++] = ' ';
        } else {
            row->render[idx++] = row->chars[i];
        }
    }
    row->render[idx] = '\0';
    row->rsize = idx;
    E.numrows++;
    E.dirty++;
}

void editor_free_row(erow *row) {
    free(row->render);
    free(row->chars);
}

void editor_del_row(int at) {
    if (at < 0 || at >= E.numrows) return;
    editor_free_row(&E.row[at]);
    memmove(&E.row[at], &E.row[at + 1], sizeof(erow) * (E.numrows - at - 1));
    E.numrows--;
    E.dirty++;
}

void editor_row_insert_char(erow *row, int at, int c) {
    if (at < 0 || at > row->size) at = row->size;
    row->chars = realloc(row->chars, row->size + 2);
    memmove(&row->chars[at + 1], &row->chars[at], row->size - at + 1);
    row->size++;
    row->chars[at] = c;
    // editor_update_row(row);
    E.dirty++;
}

void editor_row_append_string(erow *row, char *s, size_t len) {
    row->chars = realloc(row->chars, row->size + len + 1);
    memcpy(&row->chars[row->size], s, len);
    row->size += len;
    row->chars[row->size] = '\0';
    E.dirty++;
}

void editor_row_del_char(erow *row, int at) {
    if (at < 0 || at >= row->size) return;
    memmove(&row->chars[at], &row->chars[at + 1], row->size - at);
    row->size--;
    E.dirty++;
}

void editor_open(char *filename) {
    free(E.filename);
    E.filename = strdup(filename);
    FILE *fp = fopen(filename, "r");
    if (!fp) die("fopen");

    char *line = NULL;
    size_t bufsize = 0; // maximum length of the buffer - line cap

    ssize_t linelen;

    while ((linelen = getline(&line, &bufsize, fp)) != -1) {
        while (linelen > 0 && (line[linelen - 1] ==  '\r' || line[linelen - 1] == '\n'))
            linelen--;
        editor_insert_row(E.numrows, line, linelen);
    }
    free(line);
    fclose(fp);
    E.dirty = 0;
}

// append buffer
struct abuf {
    char *b;
    int len;
};

#define ABUF_INIT {NULL, 0}

void ab_append(struct abuf *ab, const char *s, int len) {
    char *new = realloc(ab->b, ab->len + len);

    if (new == NULL) return;
    memcpy(&new[ab->len], s, len);
    ab->b = new;
    ab->len += len;
}

void ab_free(struct abuf *ab) {
    free(ab->b);
}

// output
void editor_draw_rows(struct abuf *ab) {
    int y;
    for (y = 0; y < E.screenrows; y++) {
        int curr_row = y + E.rowoffset;
        if (curr_row < E.numrows) {
            int len = E.row[curr_row].size - E.coloffset;
            if (len > E.screencols)
                len = E.screencols;
            ab_append(ab, &E.row[curr_row].chars[E.coloffset], len);
            ab_append(ab, "\x1b[K\r\n", 5);
        } else {
            ab_append(ab, "~\x1b[K\r\n", 6);
        }
    }
}

void editor_draw_status_bar(struct abuf *ab) {
    ab_append(ab, "\x1b[7m", 4);

    char lstatus[80], rstatus[80];

    int leftlen = snprintf(lstatus, sizeof(lstatus), "%.20s - %d lines %s", E.filename ? E.filename : "[No Name]", E.numrows, E.dirty ? "(modified)": "");
    int rightlen = snprintf(rstatus, sizeof(rstatus), "%d/%d", E.cy + E.rowoffset, E.numrows);
    int len = leftlen;
    if (len > E.screencols) len = E.screencols;
    ab_append(ab, lstatus, len);

    while (E.screencols - len - rightlen > 0) {
        ab_append(ab, " ", 1);
        len++;
    }
    ab_append(ab, rstatus, rightlen);
    ab_append(ab, "\x1b[m\r\n", 5);
}

void editor_draw_message_bar(struct abuf *ab) {
    ab_append(ab, "\x1b[K", 3);
    int msglen = strlen(E.statusmsg);
    if (msglen > E.screencols) msglen = E.screencols;
    if (msglen && (time(NULL) - E.statusmsg_time) < 5)
        ab_append(ab, E.statusmsg, msglen);
}

void editor_refresh_screen() {
    struct abuf ab = ABUF_INIT;

    ab_append(&ab, "\x1b[?25l", 6);
    ab_append(&ab, "\x1b[H", 3);

    editor_draw_rows(&ab);
    editor_draw_status_bar(&ab);
    editor_draw_message_bar(&ab);

    char buf[32];
    snprintf(buf, sizeof(buf), "\x1b[%d;%dH", E.cy + 1, E.cx + 1);
    ab_append(&ab, buf, strlen(buf));

    ab_append(&ab, "\x1b[?25h", 6);

    write(STDOUT_FILENO, ab.b, ab.len);
    ab_free(&ab);
}

void editor_set_status_message(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(E.statusmsg, sizeof(E.statusmsg), fmt, ap);
    va_end(ap);
    E.statusmsg_time = time(NULL);
}

// input
char* editor_prompt(char *prompt) {
  size_t bufsize = 128;
  char *buf = malloc(bufsize);
  size_t buflen = 0;
  buf[0] = '\0';
  while (1) {
    editor_set_status_message(prompt, buf);
    editor_refresh_screen();
    int c = editor_read_key();

    if (c == DEL_KEY || c == CTRL_KEY('h') || c == BACKSPACE) {
      if (buflen != 0) buf[--buflen] = '\0';
    } else if (c == '\x1b') {
        editor_set_status_message("");
        free(buf);
        return NULL;
    } else if (c == '\r') {
      if (buflen != 0) {
        editor_set_status_message("");
        return buf;
      }
    } else if (!iscntrl(c) && c < 128) {
      if (buflen == bufsize - 1) {
        bufsize *= 2;
        buf = realloc(buf, bufsize);
      }
      buf[buflen++] = c;
      buf[buflen] = '\0';
    }
  }
}
void editor_move_cursor(int c) {
    switch (c) {
        case 'k':
        case ARROW_UP:
            if (E.cy > 0) {
                E.cy--;
            } else if (E.rowoffset > 0) {
                E.rowoffset--;
            }
            break;
        case 'j':
        case ARROW_DOWN:
            if (E.cy < E.screenrows - 1) {
                E.cy++;
            } else if (E.cy + E.rowoffset < E.numrows - 1) {
                E.rowoffset++;
            }
            break;
        case 'h':
        case ARROW_LEFT:
            if (E.cx > 0) {
                E.cx--;
            } else if (E.coloffset > 0) {
                E.coloffset--;
            }
            break;
        case 'l':
        case ARROW_RIGHT:
            if (E.cx < E.screencols - 1) {
                E.cx++;
            } else if(E.numrows > 0) {
                erow *row = &E.row[E.rowoffset + E.cy];
                if (row->size > E.coloffset + E.screencols) {
                    E.coloffset++;
                }
            }
            break;
    }

    if (E.numrows == 0) return;
    erow *row = &E.row[E.rowoffset + E.cy];
    if (E.coloffset + E.cx > row->size) {
        E.coloffset = row->size - 1 - E.screencols;
        if (E.coloffset < 0) E.coloffset = 0;
        E.cx = row->size - 1 - E.coloffset;
    }
}

void editor_process_keypresses() {
    static int quit_times = KILO_QUIT_TIMES;

    int c = editor_read_key();

    switch (c) {
        case '\r':
            editor_insert_newline();
            break;
        case CTRL_KEY('q'):
            if (E.dirty && quit_times > 0) {
                editor_set_status_message("WARNING!!! File has unsvaed changes. Press Ctrl-Q %d more times to quit.", quit_times);
                quit_times--;
                return;
            }
            write(STDOUT_FILENO, "\x1b[2J", 4);
            write(STDOUT_FILENO, "\x1b[H", 3);
            exit(0);
            break;
        case CTRL_KEY('s'):
            editor_save();
            break;
        case HOME_KEY:
            E.cx = 0;
            break;
        case END_KEY:
            E.cx = E.row[E.cy].size;
            break;
        case CTRL_KEY('f'):
            editor_find();
            break;
        case BACKSPACE:
        case CTRL_KEY('h'):
        case DEL_KEY:
            if (c == DEL_KEY) editor_move_cursor(ARROW_RIGHT);
            editor_del_char();
            break;
        case PAGE_UP:
            E.rowoffset -= E.screenrows;
            if (E.rowoffset < 0) {
                E.rowoffset = 0;
                E.cy = 0;
            }
            break;
        case PAGE_DOWN: {
            if (E.numrows - E.rowoffset > E.screenrows)
                E.rowoffset += E.screenrows;
            else
                E.cy = E.numrows - 1 - E.rowoffset;
            
            break;
        }
        case 'h':
        case 'j':
        case 'k':
        case 'l':
        case ARROW_UP:
        case ARROW_DOWN:
        case ARROW_LEFT:
        case ARROW_RIGHT:
            editor_move_cursor(c);
            break;
        case CTRL_KEY('l'):
        case '\x1b':
            break;
        default:
            editor_insert_char(c);
            break;
    }
    quit_times = KILO_QUIT_TIMES;
}

// editor operations

void editor_insert_char(int c) {
    if (E.cy == E.numrows) {
        editor_insert_row(E.numrows, "", 0);
    }

    editor_row_insert_char(&E.row[E.cy], E.cx, c);
    E.cx++;
}

void editor_insert_newline() {
    if (E.cx == 0) {
        editor_insert_row(E.cy, "", 0);
    } else {
        erow *row = &E.row[E.cy];
        editor_insert_row(E.cy + 1, &row->chars[E.cx], row->size - E.cx);
        row = &E.row[E.cy];
        row->size = E.cx;
        row->chars[row->size] = '\0';
    }
}

void editor_del_char() {
    if (E.cy == E.numrows) return;
    if (E.cx == 0 && E.cy == 0) return;

    erow *row = &E.row[E.cy];
    if (E.cx > 0) {
        editor_row_del_char(row, E.cx - 1);
        E.cx--;
    } else {
         E.cx = E.row[E.cy - 1].size;
         editor_row_append_string(&E.row[E.cy - 1], row->chars, row->size);
         editor_del_row(E.cy);
         E.cy--;
    }
}

void init_editor() {
    E.cx = 0;
    E.cy = 0;
    E.numrows = 0;
    E.rowoffset = 0;
    E.coloffset = 0;
    E.row = NULL;
    E.dirty = 0;
    E.filename = NULL;
    E.statusmsg[0] = '\0';
    E.statusmsg_time = 0;

    if (getWindowSize(&E.screenrows, &E.screencols) == -1)
        die("get_window_size");
    E.screenrows -= 2;
}

int main(int argc, char *argv[]) {
    enable_raw_mode();
    init_editor();
    if (argc >= 2) {
        editor_open(argv[1]);
    }

    editor_set_status_message("HELP: Ctrl-S = save | Ctrl-Q = quit");

    while (1) {
        editor_refresh_screen();
        editor_process_keypresses();
    }
    return 0;
}
