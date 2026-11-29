# s3: the software systems shell

A small Bash-like shell written in C for ELEC50014 Software Systems. You type a command, it runs it, and you get the prompt back. It supports redirection (`<`, `>`, `>>`), a built-in `cd` (including `cd -`), and pipelines of any length.

We wanted this README to explain *why* the shell works, not just list what it does. Almost everything here comes down to a few ideas from Lectures 2–4: processes, system calls, and the file descriptor table. Once those make sense, the code is fairly short.

```
gcc *.c -o s3      # we use gcc -Wall *.c -o s3 while developing, for extra warnings
./s3
```

It has to be built on Linux (we use WSL). `fork`, `execvp` and `pipe` are Unix system calls, and Windows doesn't have them.

---

## Contents

1. [Background: the kernel and system calls](#1-background-the-kernel-and-system-calls)
2. [Processes: fork, exec, wait](#2-processes-fork-exec-wait)
3. [Task 1: running commands](#3-task-1-running-commands)
4. [The file descriptor table](#4-the-file-descriptor-table)
5. [Task 2: redirection](#5-task-2-redirection)
6. [Task 3: cd and built-ins](#6-task-3-cd-and-built-ins)
7. [Task 4: pipes](#7-task-4-pipes)
8. [Little C things that caught us out](#8-little-c-things-that-caught-us-out)
9. [Testing](#9-testing)
10. [Known limitations](#10-known-limitations)

---

## 1. Background: the kernel and system calls

The **kernel** is the core of the operating system. It's the only code allowed to touch the hardware directly: the disk, the screen, memory, starting and stopping programs.

The CPU enforces this with two modes:

| Mode | Who runs in it | What it can do |
|---|---|---|
| **kernel mode** | the OS kernel | anything, including privileged instructions like I/O |
| **user mode** | normal programs, including our shell | ordinary calculations only |

So how does a user program open a file or start another program? It asks the kernel, using a **system call**. A system call is a controlled jump into kernel mode (a *trap*). The kernel checks the request is allowed, does the work, and hands back a result. Lecture 4 calls this **limited direct execution**: programs run directly on the CPU, but anything sensitive has to go through the kernel.

Our shell is mostly a sequence of system calls:

| System call | What we ask the kernel to do |
|---|---|
| `fork()` | make a copy of this process |
| `execvp()` | replace this process's program with another one |
| `wait()` | pause until a child process finishes |
| `open()` / `close()` | open or close a file |
| `dup2()` | rewire one file descriptor to point where another does |
| `pipe()` | create a pipe for two processes to talk through |
| `chdir()` / `getcwd()` | change or read the current directory |

Almost all of them report failure the same way: they return **`-1`** and set a global variable called `errno` to say why. That's why our code checks `== -1` everywhere, and why we use `perror()`, which turns `errno` into a readable message like `No such file or directory`.

---

## 2. Processes: fork, exec, wait

A **process** is a program that's running. It has its own memory, its own registers, its own current directory, and its own table of open files. The kernel keeps all of this in a **Process Control Block (PCB)**.

A shell needs to start *other* programs without stopping itself. Unix does that in three steps.

### fork(): make a copy

```c
pid_t rc = fork();
```

After this line there are **two** processes running the same code. The only way to tell them apart is the return value:

| `rc` | Meaning |
|---|---|
| `-1` | fork failed, no child was made |
| `0` | you're the **child** |
| positive | you're the **parent**, and this is the child's process ID |

The child gets a copy of the parent's memory and a copy of its file descriptor table. (The copy is lazy: memory is only actually copied when one of them writes to it. That's *copy-on-write*.) `pid_t` is just the type for a process ID, an `int` on Linux.

### exec: become something else

```c
execvp(args[0], args);
```

`execvp` throws away the current program's code and data and loads a new program in its place. It's the same process with the same PID, now running `ls` (or whatever was typed). The `v` means the arguments come as an array (a *vector*). The `p` means it searches the folders in `PATH`, so you can type `ls` instead of `/usr/bin/ls`.

Two things matter about exec:

- **If it works, it never returns.** The code that called it doesn't exist any more. So any line after `execvp` only runs if it *failed*.
- **It keeps the file descriptor table.** Everything in Tasks 2 and 4 depends on this.

### wait(): clean up

When a child finishes, it doesn't disappear completely. It stays as a **zombie** until the parent collects its exit status. `wait(NULL)` does that, and it also makes the shell pause until the command has finished, so the next prompt doesn't appear in the middle of `ls`'s output. The starter code wraps it as `reap()`.

### Putting it together

```
  shell                                  child
  ─────                                  ─────
  rc = fork() ───────────────────────▶   rc == 0
  rc > 0                                 execvp("ls", args)
  wait()  … pauses …                     (now it IS ls) prints the listing
                                         exits
  ◀─────────── child reaped ──────────────┘
  next prompt
```

---

## 3. Task 1: running commands

### The main loop

```c
while (1) {
    read_command_line(line, lwd);
    // decide what kind of command it is, then run it
}
```

`while (1)` loops forever on purpose, because a shell should keep going until the user says stop. In C, `0` is false and anything else is true, so `1` never becomes false. The only way out is the `exit` command.

### Splitting the line into words

`parse_command` uses `strtok`, which splits a string on spaces. It doesn't copy anything. It replaces each space with `'\0'` (the end-of-string marker) and points `args` at the pieces:

```
typed:   ls -l /tmp
memory:  l s \0 - l \0 / t m p \0
         ↑      ↑      ↑
      args[0] args[1] args[2]       args[3] = NULL      argsc = 3
```

The list **must end in `NULL`**, because that's how `execvp` knows where the arguments stop. That's why the loop only fills up to `MAX_ARGS - 1`: it keeps one slot free.

`argsc` is passed as `&argsc` (its address), so `parse_command` can change `main`'s copy with `*argsc = ...`. Arrays like `args` don't need the `&`, because C passes arrays as an address automatically.

### Launching

```c
void launch_program(char *args[], int argsc)
{
    if (argsc == 0)                              // empty line
        return;

    if (!strcmp(args[ARG_PROGNAME], "exit"))     // built-in: exit
        exit(0);

    pid_t rc = fork();
    if (rc < 0)
        perror("forking child failed");
    else if (rc == 0)
        child(args, argsc);
    // parent: main() calls reap()
}

void child(char *args[], int argsc)
{
    execvp(args[ARG_PROGNAME], args);
    perror("failed to execute child process");   // only reached if exec failed
    exit(1);
}
```

Why the checks are in this order:

- **Empty line first.** On an empty line `args[0]` is `NULL`, and `strcmp(NULL, ...)` crashes.
- **`exit` before `fork`.** `exit` has to end the *shell*. If we forked first, only the child would exit and the shell would carry on.
- **`exit(1)` after a failed exec.** Without it, the failed child would return into `main`'s loop and you'd have two shells running.

We didn't write any code for `ls`, `grep`, `wc` and so on. They're separate programs that live in folders like `/usr/bin`. The shell's job is just to find and start them, so anything installed on the machine works.

---

## 4. The file descriptor table

This is the idea that makes redirection and pipes possible.

Every process has a **file descriptor table (FDT)** in its PCB. Think of it as a row of numbered lockers. Each locker holds a connection to something you can read or write: a file, the terminal, a pipe. A **file descriptor** is just the locker number, a small `int`.

Every process starts with three lockers already in use:

| fd | Name | Normally connected to |
|---|---|---|
| 0 | stdin | keyboard |
| 1 | stdout | screen |
| 2 | stderr | screen |

When you `open()` a file or create a `pipe()`, the kernel puts the connection in the **lowest free locker** and gives you its number. That's usually 3, then 4, and so on.

Behind the scenes there are three layers (Lecture 3):

```
 process's FDT              system-wide Open File Table        inodes
 (one per process)          (shared by everyone)
 ┌───┬──────────┐           ┌───────────────────────────┐
 │ 0 │ ─────────┼─────────▶ │ terminal, read            │ ──▶ /dev/tty
 │ 1 │ ─────────┼─────────▶ │ terminal, write           │ ──▶ /dev/tty
 │ 3 │ ─────────┼─────────▶ │ out.txt, write, offset 0  │ ──▶ out.txt's inode
 └───┴──────────┘           └───────────────────────────┘
```

The locker number is only an **index** into this process's table. The table entry points to the kernel's open-file record (which keeps the mode and the current position), and that points to the file's inode. An inode is the file's details plus where its data sits on disk.

Unix treats almost everything as a file: regular files, the terminal, devices, pipes and network sockets all go through the same `read`, `write` and `close` calls. That's why a program like `ls` doesn't care where its output goes. It writes to fd 1, and whatever fd 1 is connected to receives the output.

**Two facts we rely on all the time:**

1. **`fork()` copies the FDT.** The child starts with the same connections as the parent. The tables are separate copies, though, so closing a locker in one process doesn't close it in the other.
2. **`exec` keeps the FDT.** So if we rewire the lockers in the child *before* exec, the new program inherits the rewiring without knowing anything about it.

### dup2: rewiring a locker

```c
dup2(oldfd, newfd);
```

This means "make `newfd` point wherever `oldfd` points" (closing whatever `newfd` pointed to before). The second argument is the one that changes.

```
after open():         after dup2(3, 1):      after close(3):
0 → keyboard          0 → keyboard           0 → keyboard
1 → screen            1 → out.txt  ◀ changed 1 → out.txt
2 → screen            2 → screen             2 → screen
3 → out.txt           3 → out.txt
```

We always close the original afterwards. It's an extra handle that nothing needs, and with pipes, leaving extra handles open causes hangs (section 7).

### Why errors go through stderr

`printf` writes to fd 1, and `perror` writes to fd 2. When someone runs `ls missing > out.txt`, only fd 1 goes into the file, so the error still appears on screen instead of being hidden in `out.txt`.

`perror` should only be used straight after a system call fails, because it prints whatever is in `errno`. For our own rules (like "no filename after `>`") nothing has set `errno`, so you'd get nonsense like `no filename supplied: Success`. For those we use `fprintf(stderr, ...)`.

---

## 5. Task 2: redirection

In Bash, the **shell** handles `>`, not the program. So `ls` must never see the `>` or the filename. If it did, it would try to list files called `>` and `out.txt`.

### Detecting it

```c
int command_with_redirection(char line[]){
    if (strchr(line, '>') || strchr(line, '<'))
        return 1;
    return 0;
}
```

`strchr` returns a pointer to the character if it's in the string, or `NULL` if it isn't. Checking for `>` also covers `>>`.

### Finding the operator and cutting the list

After parsing `ls -l > out.txt`:

```
args[0] = "ls"   args[1] = "-l"   args[2] = ">"   args[3] = "out.txt"   argsc = 4
```

`find_redirector_index` loops through `args` with `strcmp` and returns the operator's position (`2` here), or `-1` if there isn't one. Then, **in the parent, before forking**:

```c
char *operator = args[pos];       // save these first...
char *filename = args[pos + 1];
args[pos] = NULL;                 // ...then cut
argsc = pos;
```

Setting `args[pos] = NULL` means `execvp` stops reading there, so `ls` receives just `{"ls", "-l", NULL}`. The order matters: once the slot is overwritten with `NULL`, the operator is gone, so it has to be saved first.

### Rewiring in the child

```c
void child_with_output_redirected(char *args[], int argsc, char *filename, int is_append){
    int flags = O_WRONLY | O_CREAT;
    flags |= is_append ? O_APPEND : O_TRUNC;     // >> adds to the end, > empties first

    int fd = open(filename, flags, 0644);        // 0644: owner rw, everyone else r
    // check fd == -1 ...
    dup2(fd, STDOUT_FILENO);                     // fd 1 now goes to the file
    close(fd);
    child(args, argsc);                          // exec, keeps the rewired table
}
```

The open flags are bits joined with a single `|` (bitwise OR):

| Flag | Meaning |
|---|---|
| `O_WRONLY` / `O_RDONLY` | write only / read only |
| `O_CREAT` | create the file if it doesn't exist (needs the permissions argument, `0644`) |
| `O_TRUNC` | empty the file first (`>`) |
| `O_APPEND` | write at the end (`>>`) |

Input redirection is the same idea with `O_RDONLY` and `STDIN_FILENO` (fd 0) instead.

**Why this happens in the child and not the parent:** if the shell itself did `dup2(fd, 1)`, the *shell's* stdout would point at the file for good. Every prompt and every later command's output would vanish into `out.txt`. The child has its own copy of the table, so rewiring it doesn't affect the shell at all.

---

## 6. Task 3: cd and built-ins

Try running `cd` like any other command and it fails, because there's no `cd` program in `/usr/bin`. And even if there were one, it couldn't work:

- every process has its **own** current directory
- a child that changed directory would only change its own, then exit
- the shell would be exactly where it started

So `cd` has to be a **built-in**: the shell runs it in its own process with the `chdir()` system call, without forking. `exit` is a built-in for the same reason, because it has to affect the shell itself.

### Detecting it

```c
if (strncmp(line, "cd", 2) == 0 && (line[2] == ' ' || line[2] == '\0'))
```

The first two characters must be `cd`, and the third must be a space or the end of the line. Otherwise `cdrom` would count as `cd`. Note the single quotes: `' '` is a character, while `" "` is a string (an address). Mixing them up compiles, but the comparison is always false.

### Remembering where we were (`cd -`)

`main` keeps `lwd` ("last working directory"). `init_lwd` fills it with the starting folder using `getcwd`, so `cd -` always has somewhere to go back to.

```c
// 1. decide where to go: HOME for "cd", lwd for "cd -", otherwise args[1]
// 2. remember where we are now
getcwd(cwd, MAX_PROMPT_LEN - 6);
// 3. move
if (chdir(dest) == -1) { perror(...); return; }     // failed? lwd unchanged
// 4. the folder we just left becomes the "previous" one
strcpy(lwd, cwd);
```

The order is what makes `cd -` work. For `cd -`, `dest` *is* `lwd`, and `chdir` reads it in step 3, before step 4 overwrites it. Tracing it, starting in `/b` with `lwd = /a`:

| Step | `cwd` | moves to | `lwd` after |
|---|---|---|---|
| `cd -` | `/b` | `/a` (read from `lwd`) | `/b` |
| `cd -` again | `/a` | `/b` | `/a` |

So you can switch back and forth. A failed `cd` returns before step 4, so it doesn't change `lwd`.

### The prompt

`construct_shell_prompt` calls `getcwd` and builds the prompt with `snprintf`, which works like `printf` but writes into an array and never goes past the size you give it:

```c
snprintf(shell_prompt, MAX_PROMPT_LEN, "[%s s3]$", cwd);
```

If `getcwd` fails, it falls back to the plain `[s3]$` prompt.

---

## 7. Task 4: pipes

### What a pipe is

`ls | wc -l` sends the output of `ls` straight into `wc`, with no file in between. A **pipe** is a buffer inside the kernel (around 64 KB on Linux, used as a circular queue) with two ends:

```c
int fd[2];
pipe(fd);
// fd[0] = read end    fd[1] = write end
```

Like `open`, `pipe` takes the lowest free lockers, so it's usually `fd = {3, 4}`. `fd[0]` and `fd[1]` are locker numbers, not memory addresses. Whatever is written into locker 4 can be read out of locker 3. (An easy way to remember which is which: 0 is the reading end, like stdin, and 1 is the writing end, like stdout.)

### Why the parent makes the pipe

Two separate processes can only share a pipe if they both have its lockers in their tables. `fork` copies the table, so the parent creates the pipe **first**, and every child it forks afterwards inherits both ends.

### Splitting the line

`split_pipe` is `parse_command` with `"|"` as the delimiter. It fills `commands` with one string per command and returns how many there are:

```
ls -l | grep s3 | wc -l   →   "ls -l "   " grep s3 "   " wc -l"   (3)
```

Each piece is later split into words by `parse_command`, which also drops the extra spaces. That's why `ls|wc` works without spaces. We finish splitting on `|` completely before parsing any piece, because `strtok` can only follow one string at a time.

### The loop

For N commands we need N − 1 pipes. Each command reads from the previous pipe (unless it's first) and writes into a new one (unless it's last). The parent keeps the previous pipe's read end in `read_in`:

```c
int read_in = -1;                              // -1 = no previous pipe yet
for (int i = 0; i < cmdsc; i++) {
    parse_command(commands[i], args, &argsc);
    int end = (i == cmdsc - 1);

    if (!end) pipe(fd);                        // pipe to the next command

    if (fork() == 0) {                         // CHILD
        connect_pipes(read_in, end ? NULL : fd);
        // then any < or > redirection, then exec
    }

    // PARENT
    if (read_in != -1) close(read_in);         // the child has its own copy
    if (!end) {
        close(fd[1]);                          // the parent never writes
        read_in = fd[0];                       // the next command reads from here
    }
}
// then reap every child
```

`connect_pipes` does the rewiring inside each child:

```c
void connect_pipes(int read_in, int *next_pipe){
    if (read_in != -1) {                       // not first: stdin from previous pipe
        dup2(read_in, STDIN_FILENO);
        close(read_in);
    }
    if (next_pipe != NULL) {                   // not last: stdout into next pipe
        dup2(next_pipe[1], STDOUT_FILENO);
        close(next_pipe[0]);
        close(next_pipe[1]);
    }
}
```

`read_in` is an `int` because the child only needs one locker number from the previous pipe. `next_pipe` is an `int *` (the address of the `fd` array) because the child needs *both* numbers of the next pipe: one to connect and one to close. Each uses its own "nothing" value: `-1` for the int and `NULL` for the pointer.

### Trace: `ls | grep s | wc`

Say the two pipes come out as `{3,4}` and `{5,6}`:

| i | pipe made | child's stdin | child's stdout | parent closes | `read_in` becomes |
|---|---|---|---|---|---|
| 0 `ls` | {3,4} | keyboard | 4 | 4 | 3 |
| 1 `grep` | {5,6} | 3 | 6 | 3, 6 | 5 |
| 2 `wc` | none | 5 | screen | 5 | — |

### Why all the closing matters

A pipe uses its open ends to signal that the other side has finished:

- the **reader** gets end-of-input only when **every write end** is closed, in every process
- the **writer** is stopped (by `SIGPIPE`) only when **every read end** is closed

If any process still holds a write end, `wc` waits forever for more input and the shell hangs. If a writer holds the read end of its own pipe, then `yes | head -1` never finishes: `head` quits after one line, but `yes` thinks someone could still read, fills the 64 KB buffer and blocks for good. Closing every end you don't use is what prevents both.

### Redirection inside a pipeline

The first command's stdin and the last command's stdout aren't connected to a pipe, so `<` on the first and `>` on the last work naturally:

```
tr a-z A-Z < file | grep BURN | sort | wc -l
```

In the child we connect the pipes **first** and do the file redirection **second**, so a file wins if both are given. That's also how Bash handles something like `ls > f | wc`: `ls` writes to `f`, and `wc` receives nothing. That's the "`>` breaks the data stream" case from the brief.

The pipeline's children call `child()` and the redirection helpers directly rather than `launch_program`. Those functions fork, and a child that forked again would end up running the parent's half of the loop.

---

## 8. Little C things that caught us out

| Mistake | What actually happens |
|---|---|
| `if (x = 5)` | assigns 5 to `x` (always true). Comparing needs `==` |
| `args[i] == ">"` | compares memory addresses, not text. Use `strcmp(...) == 0` |
| `strcmp` returns `0` for a match | so "equal" is `strcmp(a, b) == 0`, not `if (strcmp(a, b))` |
| `' '` vs `" "` | a character vs a string's address |
| `child(*args, argsc)` | passes the first word, not the list. `*` goes down one level |
| `if (command_with_redirection)` | no brackets means it's the function's address (always true), not a call |
| `sizeof(array)` inside a function | gives the size of a pointer (8), because arrays are passed as addresses |
| a function with a non-`void` type and no `return` | the caller gets a random value. `-Wall` warns about it |
| an extra `}` | still compiles if the braces balance, but moves code out of a loop |
| a backup `.c` file in the folder | `gcc *.c` compiles it too: "multiple definition of `main`" |

`gcc -Wall` caught most of these before we ever ran the program.

---

## 9. Testing

All run by hand in `./s3` on WSL.

| Input | Expected |
|---|---|
| (Enter) | new prompt |
| `whoami`, `pwd`, `ls -l`, `wc file` | same as Bash |
| `blahblah` | error, shell keeps running |
| `exit` | quits first time |
| `echo hello > out.txt` then `cat out.txt` | `hello` |
| `echo again >> out.txt` | `hello` then `again` |
| `grep June < file` | matching lines |
| `grep x < missing.txt` | `No such file or directory` |
| `ls >` | missing-filename error |
| `cd /tmp`, `cd /`, `cd -`, `cd -` | `/tmp`, `/`, `/tmp`, `/` |
| `cd`, `cd nofolder`, `cd a b` | home, error, error (`lwd` unchanged) |
| `ls \| wc -l` | a count |
| `cat s3.c \| sort \| uniq \| wc -l` | a count (4 commands) |
| `tr a-z A-Z < s3.c \| grep INT \| sort \| wc -l` | a count |
| `ls -l \| sort > sorted.txt` | sorted listing in the file |
| `ls \| blahblah` | error, no hang |
| `yes \| head -1` | `y`, finishes straight away |

---

## 10. Known limitations

- **Quotes aren't understood.** `echo "a b"` passes `"a` and `b"` as separate words, quote marks included.
- **Redirection operators need spaces** (`ls > f`, not `ls >f`). Pipes don't, because the line is split on `|` before it's split on spaces.
- **One redirection per command**, and words after the filename (`sort < in -r`) are dropped.
- **Only spaces separate words**, not tabs.
- **`||` is treated as `|`**, because `strtok` skips the empty piece between the two bars.
- **Very long paths** are shortened in the prompt (safely, by `snprintf`).