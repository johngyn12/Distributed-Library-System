# Distributed Library System in C

A command-line distributed application using C11, TCP sockets, POSIX threads,
and SQLite. Both application programs are written in C. Python is used only
for the optional integration test.

## Requirements and build

You need a C compiler, make, POSIX sockets/pthreads, and SQLite development files.

macOS: install Command Line Tools if needed, then build:
```sh
xcode-select --install
make
```
Ubuntu/Debian (also supported through WSL on Windows):
```sh
sudo apt-get install build-essential libsqlite3-dev
make
```

## Run the application

Start the server in one terminal:
```sh
./server 5555 library.db
```
Open another terminal for each client:
```sh
./client 127.0.0.1 5555
```
For a remote client, replace 127.0.0.1 with the server's IP address and allow
TCP port 5555 through the firewall. The server listens on all IPv4 interfaces.
Use Ctrl+C to stop the server. Restart with the same database path to retain loans.

Try these commands in the client:
```text
SEARCH
SEARCH systems
BORROW john 1
LOANS john
RETURN john 1
QUIT
```

| Command | Remote operation |
|---|---|
| SEARCH keyword | Search titles/authors; an empty keyword lists all books |
| BORROW user id | Borrow an available book if the user has not already borrowed it |
| RETURN user id | Remove that user's loan for the specified book |
| LOANS user | List the user's currently borrowed books |

User IDs contain 1–32 ASCII letters, digits, underscores, or hyphens.
Book IDs must be positive integers. Commands are uppercase. User IDs identify
borrowers; they are not authenticated accounts.

Initial catalogue:

| ID | Title | Copies |
|---|---|---|
| 1 | The C Programming Language | 1 |
| 2 | Distributed Systems | 2 |
| 3 | Operating System Concepts | 2 |

SEARCH output columns are ID, title, author, available copies. LOANS output
columns are ID, title, author. An empty result contains only OK.

## Source files

| File | Purpose |
|---|---|
| client.c | Connect, read commands, construct requests, and display responses |
| server.c | Accept clients, validate requests, execute database operations |
| common.h | Read complete newline-delimited messages and send all bytes |
| Makefile | Compile the C programs |
| test.py | Optional integration tests using the Python standard library |

## Client code explained

### 1. Enable POSIX declarations

`#define _POSIX_C_SOURCE 200809L` requests POSIX.1-2008 declarations from system
headers. It must appear before the headers. Functions such as getaddrinfo()
then have their declarations available in strict C compilation modes.

### 2. Connect to the server: connect_to_server()

getaddrinfo() converts the hostname and port into possible network addresses.
SOCK_STREAM requests a TCP stream; AF_UNSPEC allows IPv4 or IPv6 candidates.
The loop creates a socket for each candidate and calls connect(). A successful
connect() returns zero. A failed socket is closed before trying another address.
freeaddrinfo() releases the address list. The function returns a connected file
descriptor, or -1 if no candidate succeeds.

### 3. Read and validate input: main()

The program requires two arguments: host and port. SIGPIPE is ignored so a
broken connection can be reported as a send error instead of killing the process.
fgets() reads one command. fflush(stdout) makes the prompt visible immediately.
An overlong line is discarded completely. strcspn() locates the newline so it can
be replaced with a null terminator. QUIT closes the connection locally.

### 4. Construct a request: build_request()

strchr() finds the first space. Replacing it with '\0' separates the command
from its argument without allocating another string. strcmp() returns zero
when strings match. SEARCH preserves spaces inside its keyword. BORROW and
RETURN split their arguments into a user ID and book ID.

For example, the human input `BORROW tim 1` becomes the byte sequence
`BORROW\ttim\t1\n`. TAB separates fields; LF ends the request. snprintf()
formats this sequence into the request buffer. The server performs authoritative
validation, including checking IDs and user names.

### 5. Send and receive

send_all() loops because one send() may write only part of a request.
display_response() calls read_line() repeatedly because a response may contain
several lines. A line containing only `.` ends that response. The client can
then accept another command on the same connection. Network errors close the
socket and return a nonzero exit status.

## Server code explained

### Startup and accepting connections: main()

The server validates its optional port, opens the database, creates missing
tables, and inserts sample books without replacing existing records. It creates
a TCP socket, enables address reuse, binds to the port, and calls listen().
accept() returns a new socket for each client. A heap-allocated socket descriptor
is passed to a new thread; this avoids passing the address of a loop variable
that could change before the thread reads it. Failed thread creation closes
that socket and frees its allocation. Detached threads release their resources
when they finish.

### Handling a client: serve()

Each thread reads complete requests until the client disconnects. It locks the
shared database mutex, calls execute(), and unlocks the mutex. Sending happens
after unlocking, so a slow receiver does not hold the database lock. The response
is followed by a dot line. The handler closes its socket when it finishes.

### Validating and executing: execute()

The handler splits TAB-separated fields, selects an SQL operation, and validates
the arguments. number() parses positive integers with strtol() and rejects
trailing characters and overflow. user_ok() checks the permitted user-ID format.

sqlite3_prepare_v2() creates a prepared statement. sqlite3_bind_text() and
sqlite3_bind_int() bind input as data rather than SQL syntax. sqlite3_step()
returns SQLITE_ROW for each selected row and SQLITE_DONE when finished.
Rows are formatted into a bounded response buffer. sqlite3_finalize() releases
the statement, including on error paths.

BORROW uses one conditional INSERT: the book must exist, have a free copy, and
not already be borrowed by that user. RETURN deletes the matching loan.
sqlite3_changes() distinguishes a successful modification from no matching row.
Unexpected database errors are logged on the server and returned as a storage
error to the client.

## Concurrency and persistent storage

A separate thread handles each connection, while one mutex serializes database
operations on the shared connection. Two clients therefore cannot both borrow
the last available copy. This is concurrent client handling with serialized
storage operations, rather than parallel database execution.

The books table stores id, title, author, and total copies. The loans table
stores user and book_id, with a composite primary key to prevent duplicate loans
and a foreign key to books. Available copies are calculated as total copies
minus current loans. SQLite commits each modification as an automatic transaction
before the server sends success. Loans survive process restarts.

## Shared networking helpers

read_line() reads until LF, independent of TCP packet boundaries. It returns
1 for a valid line, 0 for clean EOF, -1 for a read error, or -2 for an oversized,
binary, or incomplete frame. An invalid frame causes the server to report an
error and close the connection. send_all() retries interrupted calls and partial
writes until every byte is sent or an error occurs.

## Wire protocol

Fields use TAB; messages use LF. Escapes below describe actual TAB/LF bytes:
```text
SEARCH\tkeyword\n
BORROW\tuser\tbook_id\n
RETURN\tuser\tbook_id\n
LOANS\tuser\n
```
Responses start with OK or ERR and end with a dot line:
```text
OK\n
<optional data rows>\n
.\n
```
```text
OK\tOperation completed\n
.\n
```
```text
ERR\t<reason>\n
.\n
```
There is one response per request. The interactive client waits for the complete
response before sending its next request. QUIT is not a wire command.
Requests allow up to 511 bytes before LF. The server response buffer is 32 KiB;
if results exceed it, the server asks the client to refine the search.

## Testing and validation

After building, run:
```sh
python3 test.py
```
Tests use a temporary database and cover all four operations, duplicate loans,
wrong-user returns, unknown books, invalid IDs/commands, oversized frames,
fragmented requests, multiple requests sent together, persistence after restart,
and the actual C client. Twelve clients compete for one copy; exactly one must
succeed.

The revised client and server passed these integration tests and compiled with
-Wall -Wextra -Wpedantic without warnings in the execution environment.
That environment lacked the SQLite development header and could not install it.
Server validation therefore used temporary declarations for the SQLite API and
the installed libsqlite3.so.0. Those temporary declarations are not included in
this source package. Run the standard Makefile on a machine with the development
package to validate the normal build path.

## Limitations

This academic demo has one server and one database, without authentication,
authorization, TLS, replication, or failover. Use it on a trusted network.
Threads are not capped and connections have no idle timeout. Results are not
paginated. Catalogue administration is not implemented. SQLite lower() handles
ASCII case folding but not full Unicode case folding. Clients report connection
failure without automatically retrying a modification that may already have
committed. Do not run multiple server processes against the same database.
"# Distributed-Library-System" 
