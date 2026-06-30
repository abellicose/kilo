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
#define CTRL_KEY(c) ((c) & 0x1f)

enum editorKey {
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
    char *filename;
    char statusmsg[80];
    time_t statusmsg_time;

    struct termios orig_termios;
};

struct editor_config E;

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
void editor_append_row(char *s, size_t len) {
    E.row = realloc(E.row, sizeof(erow) * (E.numrows + 1));

    int at = E.numrows;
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
}

void editor_row_isnert_char(erow *row, int at, int c) {
    if (at < 0 || at > row->size) at = row->size;
    row->chars = realloc(row->chars, row->size + 2);
    memmove(&row->chars[at + 1], row->chars[at], row->size - at + 1);
    row->size++;
    row->chars[at] = c;
    editor_update_row(row)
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
        editor_append_row(line, linelen);
    }
    free(line);
    fclose(fp);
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

    int leftlen = snprintf(lstatus, sizeof(lstatus), "%.20s - %d lines", E.filename ? E.filename : "[No Name]", E.numrows);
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
    int c = editor_read_key();

    switch (c) {
        case CTRL_KEY('q'):
            write(STDOUT_FILENO, "\x1b[2J", 4);
            write(STDOUT_FILENO, "\x1b[H", 3);
            exit(0);
            break;
        case HOME_KEY:
            E.cx = 0;
            break;
        case END_KEY:
            E.cx = E.row[E.cy].size;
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
    }
}

void init_editor() {
    E.cx = 0;
    E.cy = 0;
    E.numrows = 0;
    E.rowoffset = 0;
    E.coloffset = 0;
    E.row = NULL;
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

    editor_set_status_message("HELP: Ctrl-Q = quit");

    while (1) {
        editor_refresh_screen();
        editor_process_keypresses();
    }
    return 0;
}
