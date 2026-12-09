#define _POSIX_C_SOURCE 200809L
#include "common.h"
#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
static sqlite3 *db;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static int number(const char *s) {
    char *end;
    errno = 0;
    long n = strtol(s, &end, 10);
    return errno || !*s || *end || n < 1 || n > INT_MAX ? 0 : (int)n;
}

static int user_ok(const char *s) {
    size_t n = strlen(s);
    if (!n || n > 32) {
        return 0;
    }
    for (; *s; s++) {
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '-')) {
            return 0;
        }
    }
    return 1;
}

static void execute(char *line, char *out, size_t cap) {
    char *arg = strchr(line, '\t');
    if (arg) {
        *arg++ = 0;
    }
    sqlite3_stmt *st = NULL;
    const char *sql = NULL;
    int id = 0;
    char *user = NULL;
    if (!strcmp(line, "SEARCH") && arg) {
        sql = 
            "SELECT id,title,author,copies-(SELECT count(*) FROM loans WHERE "
            "book_id=books.id) FROM books WHERE instr(lower(title),lower(?1))>0 OR "
            "instr(lower(author),lower(?1))>0 ORDER BY id";
    }
    else if (!strcmp(line, "LOANS") && arg && user_ok(arg)) {
        sql = 
            "SELECT books.id,title,author FROM loans JOIN books ON "
            "books.id=book_id WHERE user=?1 ORDER BY books.id";
    }
    else if ((!strcmp(line, "BORROW") || !strcmp(line, "RETURN")) && arg) {
        user = arg;
        char *p = strchr(arg, '\t');
        if (!p) {
            snprintf(out, cap, "ERR\tExpected user and book ID\n");
            return;
        }
        *p++ = 0;
        id = number(p);
        if (!user_ok(user) || !id) {
            snprintf(out, cap, "ERR\tInvalid user or book ID\n");
            return;
        }
        sql = !strcmp(line, "BORROW") ?             
        "INSERT INTO loans(user,book_id) SELECT ?1,id FROM books WHERE id="
        "?2 AND (SELECT count(*) FROM loans WHERE book_id=?2)<copies AND N"
        "OT EXISTS(SELECT 1 FROM loans WHERE user=?1 AND book_id=?2)" :             "DELETE FROM loans WHERE user=?1 AND book_id=?2";
    }
    if (!sql) {
        snprintf(out, cap, "ERR\tInvalid command or arguments\n");
        return;
    }
    if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) {
        goto error;
    }

    sqlite3_bind_text(st, 1, user ? user : arg, -1, SQLITE_TRANSIENT);
    if (id) {
        sqlite3_bind_int(st, 2, id);
    }
    size_t used = (size_t)snprintf(out, cap, "OK\n");
    int rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        char row[1024];
        int len;
        if (!strcmp(line, "SEARCH")) {
            len = snprintf(row, sizeof row, "%d\t%s\t%s\t%d\n", sqlite3_column_int(st,0), sqlite3_column_text(st,1), sqlite3_column_text(st,2), sqlite3_column_int(st,3));
        }
        else {
            len = snprintf(row, sizeof row, "%d\t%s\t%s\n", sqlite3_column_int(st,0), sqlite3_column_text(st,1), sqlite3_column_text(st,2));
        }
        if (len < 0 || (size_t)len >= sizeof row || used + (size_t)len + 1 >= cap) {
            sqlite3_finalize(st);
            snprintf(out, cap, "ERR\tResult too large; refine search\n");
            return;
        }
        memcpy(out + used, row, (size_t)len + 1);
        used += (size_t)len;
    }
    if (rc != SQLITE_DONE) {
        goto error;
    }
    if (id) {
        snprintf(out, cap, sqlite3_changes(db) ? "OK\tOperation completed\n" : "ERR\tBook unavailable, already borrowed, unknown, or loan not found\n");
    }
    sqlite3_finalize(st);
    return;
error:
    fprintf(stderr, "SQLite: %s\n", sqlite3_errmsg(db));
    sqlite3_finalize(st);
    snprintf(out, cap, "ERR\tStorage error\n");
}

static void *serve(void *arg) {
    int fd = *(int *)arg;
    free(arg);
    char line[512], out[32768];
    int rc;
    while ((rc = read_line(fd, line, sizeof line)) != 0) {
        if (rc == -1) {
            break;
        }
        if (rc == -2) {
            snprintf(out, sizeof out, "ERR\tInvalid or oversized frame\n");
        }
        else {
            pthread_mutex_lock(&lock);
            execute(line, out, sizeof out);
            pthread_mutex_unlock(&lock);
        }
        if (send_all(fd, out, strlen(out)) || send_all(fd, ".\n", 2)) {
            break;
        }
        if (rc == -2) {
            break;
        }
    }
    close(fd);
    return NULL;
}

int main(int argc, char **argv) {
    int port = argc > 1 ? number(argv[1]) : 5555;
    if (!port || port > 65535 || argc > 3) {
        fprintf(stderr,"Usage: %s [port] [database]\n",argv[0]);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    if (sqlite3_open(argc > 2 ? argv[2] : "library.db", &db) != SQLITE_OK) {
        fprintf(stderr,"Cannot open database\n");
        return 1;
    }
    const char *schema = 
        "PRAGMA foreign_keys=ON; CREATE TABLE IF NOT EXISTS books(id INTEG"
        "ER PRIMARY KEY,title TEXT NOT NULL,author TEXT NOT NULL,copies IN"
        "TEGER NOT NULL CHECK(copies>0)); CREATE TABLE IF NOT EXISTS loans"
        "(user TEXT NOT NULL,book_id INTEGER REFERENCES books(id),PRIMARY "
        "KEY(user,book_id)); INSERT OR IGNORE INTO books VALUES(1,'The C P"
        "rogramming Language','Kernighan and Ritchie',1),(2,'Distributed S"
        "ystems','Tanenbaum and van Steen',2),(3,'Operating System Concept"
        "s','Silberschatz',2);";
    if (sqlite3_exec(db,schema,NULL,NULL,NULL) != SQLITE_OK) {
        fprintf(stderr,"Database initialization failed: %s\n",sqlite3_errmsg(db));
        return 1;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0), yes = 1;
    if (fd < 0) {
        perror("socket");
        return 1;
    }
    setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons((unsigned short)port),
        .sin_addr.s_addr = htonl(INADDR_ANY)
    };
    if (bind(fd,(struct sockaddr *)&addr,sizeof addr) || listen(fd,32)) {
        perror("bind/listen");
        return 1;
    }
    printf("Library server listening on %d\n",port);
    fflush(stdout);
    for (;;) {
        int c = accept(fd,NULL,NULL);
        if (c < 0) {
            if(errno==EINTR) {
                continue;
            }
            perror("accept");
            continue;
        }
        int *p = malloc(sizeof *p);
        if (!p) {
            close(c);
            continue;
        }
        *p=c;
        pthread_t t;
        if (pthread_create(&t,NULL,serve,p)) {
            close(c);
            free(p);
        }
        else {
            pthread_detach(t);
        }
    }
}
