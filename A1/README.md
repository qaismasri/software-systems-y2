# s3: the software systems shell

A small Bash-like shell written in C for ELEC50014 Software Systems. You type a command, it runs it, and you get the prompt back. It supports:

- running any installed program, with arguments
- redirection: `<`, `>`, `>>`
- a built-in `cd`, including `cd` (home) and `cd -` (back)
- pipelines of any length: `a | b | c`
- batches: `a ; b ; c`
- subshells, nested to any depth: `(cd /tmp ; (ls ; pwd)) | wc -l`

We wanted this README to explain *why* the shell works, not just list features. Almost everything comes down to a few ideas from Lectures 2–4: processes, system calls, and the file descriptor table. Once those make sense, the code is fairly short.

```
gcc *.c -o s3      # we use gcc -Wall *.c -o s3 while developing, for extra warnings
./s3
```

It has to be built on Linux (we used WSL). `fork`, `execvp` and `pipe` are Unix system calls that Windows doesn't have.

---

## Contents

**Background**
1. [The kernel and system calls](#1-the-kernel-and-system-calls)
2. [Processes: fork, exec, wait](#2-processes-fork-exec-wait)
3. [The file descriptor table](#3-the-file-descriptor-table)

**How the shell is put together**

4. [Files and the path a command takes](#4-files-and-the-path-a-command-takes)

**The tasks**

5. [Task 1: running commands](#5-task-1-running-commands)
6. [Task 2: redirection](#6-task-2-redirection)
7. [Task 3: cd and built-ins](#7-task-3-cd-and-built-ins)
8. [Task 4: pipes](#8-task-4-pipes)
9. [Task 5: batches](#9-task-5-batches)
10. [Tasks 6 and 7: subshells and nesting](#10-tasks-6-and-7-subshells-and-nesting)

**Wrapping up**

11. [Little C things that caught us out](#11-little-c-things-that-caught-us-out)
12. [Testing](#12-testing)
13. [Known limitations](#13-known-limitations)

---

# Background

## 1. The kernel and system calls

The **kernel** is the core of the operating system. It's the only code allowed to touch the hardware directly: the disk, the screen, memory, starting and stopping programs.

The CPU enforces this with two modes:

| Mode | Who runs in it | What it can do |
|---|---|---|
| **kernel mode** | the OS kernel | anything, including privileged instructions like I/O |
| **user mode** | normal programs, including our shell | ordinary calculations only |

So how does a user program open a file or start another program? It asks the kernel, through a **system call**. A system call is a controlled jump into kernel mode (a *trap*). The kernel checks the request is allowed, does the work, and hands back a result. Lecture 4 calls this **limited direct execution**: programs run directly on the CPU, but anything sensitive goes through the kernel.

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

Almost all of them report failure the same way: they return **`-1`** and set a global variable called `errno` to say why. That's why the code checks `== -1` everywhere, and why we use `perror()`, which turns `errno` into a readable message like `No such file or directory`.

A permission error like `Permission denied` when writing into `/var/log` is the kernel enforcing ordinary file permissions. That folder belongs to the root user, so a normal user can't create files in it, and Bash gives the same error.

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

Three things matter about exec:

- **If it works, it never returns.** The code that called it doesn't exist any more, so any line after `execvp` only runs if it *failed*.
- **It keeps the file descriptor table.** Everything in redirection and pipes depends on this.
- **It hands the argument array to the new program.** The kernel copies the array onto the new process's stack, and the C startup code passes it to `main` as `argc` and `argv`. More on this in the subshell section.

### wait(): clean up

When a child finishes, it doesn't disappear completely. It stays as a **zombie** until the parent collects its exit status. `wait(NULL)` does that, and it also makes the shell pause until the command has finished, so the next prompt doesn't appear in the middle of the output. The starter code wraps it as `reap()`.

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

## 3. The file descriptor table

This is the idea that makes redirection and pipes possible.

Every process has a **file descriptor table (FDT)** in its PCB. Think of it as a row of numbered lockers. Each locker holds a connection to something you can read or write: a file, the terminal, a pipe. A **file descriptor** is just the locker number, a small `int`. It's an index into the table, not a memory address.

Every process starts with three lockers in use:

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

The locker number indexes this process's table. The table entry points to the kernel's open-file record (which keeps the mode and current position), and that points to the file's inode, which holds the file's details and where its data sits on disk.

Unix treats almost everything as a file: regular files, the terminal, devices, pipes and network sockets all go through the same `read`, `write` and `close` calls. That's why `ls` doesn't care where its output goes. It writes to fd 1, and whatever fd 1 is connected to receives the output.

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

We always close the original afterwards. It's an extra handle nothing needs, and with pipes, leaving extra handles open causes hangs (section 8).

### Why errors go through stderr

`printf` writes to fd 1, and `perror` writes to fd 2. When someone runs `ls missing > out.txt`, only fd 1 goes into the file, so the error still appears on screen instead of being hidden in `out.txt`.

`perror` should only be used straight after a system call fails, because it prints whatever is in `errno`. For our own rules (like "no filename after `>`") nothing has set `errno`, and you'd get nonsense like `no filename supplied: Success`. For those we use `fprintf(stderr, ...)`.

---

# How the shell is put together

## 4. Files and the path a command takes

| File | What's in it |
|---|---|
| `s3main.c` | `main`: works out the shell's own path, then either runs one line (subshell mode) or loops with a prompt |
| `s3.h` | library includes, constants (`MAX_LINE`, `MAX_ARGS`, `MAX_CMDS`…), and a declaration of every function |
| `s3.c` | all the function bodies |

A header is a list of promises: it says which functions exist and what they take, and `s3.c` keeps those promises by defining them. Every `.c` file does `#include "s3.h"` (quotes, not angle brackets, because angle brackets only search the system folders).

C arrays need a fixed size when the program is compiled, so the constants in `s3.h` set the limits: the longest line, the most words in a command, the most commands in a pipeline or batch.

### What happens to every line

Every line goes through the same route. A line with no `;` is just a batch of one command, and a single command is just a pipeline of one.

```
main
 └─ run_line(line)
      ├─ split_batches             → pieces, split on ';' outside any brackets
      └─ launch_program_batched    → for each piece:
            cd?                → run_cd                        (no fork: built-in)
            contains '|'?      → split_pipe → launch_program_with_pipes
                                                └─ each child: subshell? → re-run s3
                                                               otherwise → redirect if needed, exec
            starts with '('?   → launch_program_subshell       (fork, re-run s3, reap)
            contains < or >?   → launch_program_with_redirection
            otherwise          → launch_program
```

The order of the checks matters:

- **`cd` first**, because it must run in the shell itself.
- **pipes before subshells**, because `(a ; b) | c` is a pipeline that *contains* a subshell, so the pipeline code has to see it.
- **redirection before plain commands**, because both start out as ordinary words.

---

# The tasks

## 5. Task 1: running commands

### The main loop

```c
while (1) {
    read_command_line(line, lwd);
    run_line(line, lwd);
}
```

`while (1)` loops forever on purpose, because a shell should keep going until the user says stop. In C, `0` is false and anything else is true, so `1` never becomes false. The way out is the `exit` command.

### Splitting a command into words

`parse_command` uses `strtok`, which splits a string on spaces. It doesn't copy anything. It replaces each space with `'\0'` (the end-of-string marker) and points `args` at the pieces:

```
typed:   ls -l /tmp
memory:  l s \0 - l \0 / t m p \0
         ↑      ↑      ↑
      args[0] args[1] args[2]       args[3] = NULL      argsc = 3
```

The shell runs **one** program, `args[0]`, and passes the rest of the words to it as its arguments. The list **must end in `NULL`**, because that's how `execvp` knows where the arguments stop. That's why the loop only fills up to `MAX_ARGS - 1`, keeping one slot free.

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
    // parent: the caller reaps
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
- **`exit` before `fork`.** `exit` has to end the *shell*. If we forked first, only the child would exit.
- **`exit(1)` after a failed exec.** Without it, the failed child would return into the shell's loop and you'd have two shells running.

We didn't write any code for `ls`, `grep`, `wc` and so on. They're separate programs that live in folders like `/usr/bin`. The shell's job is to find and start them, so anything installed on the machine works.

---

## 6. Task 2: redirection

In Bash, the **shell** handles `>`, not the program. So `ls` must never see the `>` or the filename. If it did, it would try to list files called `>` and `out.txt`.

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

Setting `args[pos] = NULL` makes `execvp` stop reading there, so `ls` receives just `{"ls", "-l", NULL}`. The order matters: once the slot is `NULL`, the operator is gone, so it has to be saved first.

### Rewiring in the child

```c
void child_with_output_redirected(char *args[], int argsc, char *filename, int is_append){
    int flags = O_WRONLY | O_CREAT;
    flags |= is_append ? O_APPEND : O_TRUNC;     // >> adds to the end, > empties first

    int fd = open(filename, flags, 0644);        // 0644: owner can read/write, others read
    // check fd == -1 ...
    dup2(fd, STDOUT_FILENO);                     // fd 1 now goes to the file
    close(fd);
    child(args, argsc);                          // exec, which keeps the rewired table
}
```

The open flags are bits combined with a single `|` (bitwise OR):

| Flag | Meaning |
|---|---|
| `O_WRONLY` / `O_RDONLY` | write only / read only |
| `O_CREAT` | create the file if it doesn't exist (needs the permissions argument, `0644`) |
| `O_TRUNC` | empty the file first (`>`) |
| `O_APPEND` | write at the end (`>>`) |

Input redirection is the same idea with `O_RDONLY` and `STDIN_FILENO` (fd 0).

**Why this happens in the child:** if the shell itself did `dup2(fd, 1)`, the *shell's* stdout would point at the file for good, and every later prompt and output would vanish into it. The child has its own copy of the table, so rewiring it doesn't affect the shell.

---

## 7. Task 3: cd and built-ins

Running `cd` like any other command fails, because there's no `cd` program in `/usr/bin`. And even if there were, it couldn't work:

- every process has its **own** current directory
- a child that changed directory would only change its own, then exit
- the shell would be exactly where it started

So `cd` is a **built-in**: the shell runs it in its own process with `chdir()`, without forking. `exit` is a built-in for the same reason.

### Detecting it

```c
if (strncmp(line, "cd", 2) == 0 && (line[2] == ' ' || line[2] == '\0'))
```

The first two characters must be `cd`, and the third must be a space or the end of the line. Otherwise `cdrom` would count. Note the single quotes: `' '` is a character, while `" "` would be a string (an address), and the comparison would always be false.

### Remembering where we were (`cd -`)

`main` keeps `lwd` ("last working directory"), filled at startup by `init_lwd` using `getcwd`.

```c
// 1. decide where to go: HOME for "cd", lwd for "cd -", otherwise args[1]
// 2. remember where we are now
getcwd(cwd, MAX_PROMPT_LEN - 6);
// 3. move
if (chdir(dest) == -1) { perror(...); return; }     // failed? lwd unchanged
// 4. the folder we just left becomes the "previous" one
strcpy(lwd, cwd);
```

The order is what makes `cd -` work. For `cd -`, `dest` *is* `lwd`, and `chdir` reads it in step 3, before step 4 overwrites it. Starting in `/b` with `lwd = /a`:

| Step | `cwd` | moves to | `lwd` after |
|---|---|---|---|
| `cd -` | `/b` | `/a` (read from `lwd`) | `/b` |
| `cd -` again | `/a` | `/b` | `/a` |

A failed `cd` returns before step 4, so it doesn't change `lwd`.

### The prompt

`construct_shell_prompt` calls `getcwd` and builds the prompt with `snprintf`, which works like `printf` but writes into an array and never goes past the size you give it:

```c
snprintf(shell_prompt, MAX_PROMPT_LEN, "[%s s3]$", cwd);
```

If `getcwd` fails, it falls back to a plain `[s3]$`.

---

## 8. Task 4: pipes

### What a pipe is

`ls | wc -l` sends the output of `ls` straight into `wc`, with no file in between. A **pipe** is a buffer inside the kernel (around 64 KB on Linux, used as a circular queue) with two ends:

```c
int fd[2];
pipe(fd);
// fd[0] = read end    fd[1] = write end
```

Like `open`, `pipe` takes the lowest free lockers, so it's usually `{3, 4}`. Whatever is written into locker 4 can be read out of locker 3. (To remember which is which: 0 is the reading end, like stdin, and 1 is the writing end, like stdout.)

### Why the parent makes the pipe

Two processes can only share a pipe if both have its lockers in their tables. `fork` copies the table, so the parent creates the pipe **first**, and the children forked afterwards inherit both ends.

### The loop

For N commands we need N − 1 pipes. Each command reads from the previous pipe (unless it's first) and writes into a new one (unless it's last). The parent keeps the previous pipe's read end in `read_in`:

```c
int read_in = -1;                              // -1 = no previous pipe yet
for (int i = 0; i < cmdsc; i++) {
    int end = (i == cmdsc - 1);
    if (!end) pipe(fd);                        // pipe to the next command

    if (fork() == 0) {                         // CHILD
        connect_pipes(read_in, end ? NULL : fd);
        // then: subshell → re-run s3, otherwise redirection if any, then exec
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

`read_in` is an `int` because the child only needs one locker number from the previous pipe. `next_pipe` is an `int *` (the address of the `fd` array) because the child needs *both* numbers of the next pipe, one to connect and one to close. Each has its own "nothing" value: `-1` for the int, `NULL` for the pointer.

`read_in` is only updated by the parent, and only **after** forking. The child gets a copy of the value from *before* the update, which is exactly the pipe it should read from.

### Trace: `ls | grep s | wc`

Say the pipes come out as `{3,4}` and `{5,6}`:

| i | pipe made | child's stdin | child's stdout | parent closes | `read_in` becomes |
|---|---|---|---|---|---|
| 0 `ls` | {3,4} | keyboard | 4 | 4 | 3 |
| 1 `grep` | {5,6} | 3 | 6 | 3, 6 | 5 |
| 2 `wc` | none | 5 | screen | 5 | — |

### Why all the closing matters

A pipe uses its open ends to signal that the other side has finished:

- the **reader** gets end-of-input only when **every write end** is closed, in every process
- the **writer** is stopped (by `SIGPIPE`) only when **every read end** is closed

If any process still holds a write end, `wc` waits forever for more input and the shell hangs. If a writer holds the read end of its own pipe, `yes | head -1` never finishes: `head` quits after one line, but `yes` thinks someone could still read, fills the 64 KB buffer and blocks. Closing every end you don't use is what prevents both.

### Redirection inside a pipeline

The first command's stdin and the last command's stdout aren't connected to a pipe, so `<` on the first and `>` on the last work naturally:

```
tr a-z A-Z < file | grep BURN | sort | wc -l
```

In the child we connect the pipes **first** and the file **second**, so a file wins if both are given. That's how Bash treats `ls > f | wc` too: `ls` writes to `f`, and `wc` receives nothing. That's the "`>` breaks the data stream" case from the brief.

The pipeline's children call `child()` and the redirection helpers directly, rather than `launch_program`. Those functions fork, and a child that forked again would end up running the parent's half of the loop.

---

## 9. Task 5: batches

`a ; b ; c` runs each command in turn, whether or not the previous one worked. The line is split on `;` into pieces, and each piece goes through the same checks as a single command.

The bugs we hit here were all about **the order of operations on a string**:

- **Check, then parse.** `parse_command` writes `'\0'` into the string. If you parse first and then check for `>` or `|`, the string now ends after the first word and the check finds nothing. So every piece is classified *before* anything modifies it.
- **Leading spaces.** After splitting `pwd ; cd /tmp`, the second piece is `" cd /tmp"`. `is_cd` looks at the first two characters, which are ` c`. We skip leading spaces by moving the pointer forward, with no copying:
  ```c
  while (*commands[i] == ' ')
      commands[i]++;
  ```
- **One `lwd`, shared.** `cd` inside a batch has to update the same `lwd` that `main` owns, so it's passed in as a parameter rather than being a new local variable.

Because a line with no `;` is just a batch of one, `run_line` sends *every* line this way, so there's only one copy of the "what kind of command is this?" logic.

---

## 10. Tasks 6 and 7: subshells and nesting

### What a subshell is

A **subshell** is a separate copy of the shell, running as a child process, which runs a group of commands and then exits:

```
pwd                  →  /home/anay
(cd /tmp ; pwd)      →  /tmp
pwd                  →  /home/anay        ← still here
```

The `cd` happened in the child shell. When the child exits, its directory goes with it. It's the same reason `cd` has to be a built-in, except that here the isolation is exactly what we want.

The brackets also let a group of commands act as **one unit**, for example to pipe their combined output:

```
(echo first ; echo second) | wc -l      →  2
```

### Splitting has to respect brackets

`strtok` can't do this. In `(cd /var/log ; cat syslog) | sort`, it would split at the `;` inside the brackets. So we wrote one splitter, `split(line, separator, pieces)`, that walks the line and keeps a **depth** count:

```c
for each character:
    '('                        → depth++
    ')'                        → depth--   (below 0 means a ')' with no '(' → error)
    separator and depth == 0   → write '\0' here; the next piece starts after it
at the end: depth != 0         → unmatched brackets → error, run nothing
```

`split_batches` and `split_pipe` are now one-line wrappers around it, with `';'` and `'|'`. The brief says nesting "may need a stack to match parentheses". The depth counter *is* that stack: with only one kind of bracket, all you ever need to know about the stack is its height.

It's still one pass over the line, O(n), the same as `strtok`. It just compares a couple more characters per step.

### Re-running the shell

The brief asks for subshells to be made by running the shell binary again. So a subshell is just a command whose program happens to be **our own shell**:

```c
char *subshell_line = open_subshell(piece);              // "(cd /tmp ; ls)" → "cd /tmp ; ls"
char *sub_args[] = {shell_path, subshell_line, NULL};
execvp(shell_path, sub_args);
```

`open_subshell` strips the outer brackets **in place**: it skips the spaces and the `(`, finds the *matching* `)` using the same depth count, writes `'\0'` over it, and returns a pointer into the existing line. Nothing is copied, so there's no local buffer that could disappear when the function returns.

### Where `argc` and `argv` come from

Nothing in our code calls `main`. When a program is exec'd, the kernel copies the argument array onto the new process's stack (Lecture 3: exec "reinitializes the stack so that it includes the command-line arguments"), and the C startup code then calls `main(argc, argv)`. `argv` is that array, and `argc` is how many entries it has.

So whoever starts our shell decides what `main` sees:

| Started by | `argv` | `argc` | What `s3` does |
|---|---|---|---|
| a person typing `./s3` in Bash | `{"./s3", NULL}` | 1 | shows a prompt and loops |
| our own shell, for a subshell | `{".../s3", "cd /tmp ; ls", NULL}` | 2 | runs `argv[1]` once, then returns |

```
our shell                          child                              new s3 process
─────────                          ─────                              ──────────────
sees "(cd /tmp ; ls)"
fork ──────────────────────────▶   sub_args = {shell_path, "cd /tmp ; ls", NULL}
                                   execvp(shell_path, sub_args)
                                   ── kernel copies sub_args to the new stack ──▶
                                                                      main(2, argv)
                                                                      run_line("cd /tmp ; ls")
                                                                      return 0
reap() ◀───────────────────────────────────────────────────────────────────┘
```

In subshell mode, `main` copies `argv[1]` into its own `line` buffer with `strncpy`, and then sets the last byte to `'\0'` itself. (`strncpy` doesn't add one if it has to cut the string short.)

### Input and output come for free

We didn't write any special plumbing for subshells. In `(cd /var/log ; cat syslog) | sort`, the subshell is just the first piece of a pipeline. Its child has stdout connected to the pipe by `connect_pipes` like any other piece, then execs `s3`. The new `s3` inherits that table, and so do the commands it runs. The output ends up in the pipe because exec keeps the file descriptor table.

### Nesting

Nesting works because each subshell is a full copy of the shell. Each level only deals with its own outermost brackets:

```
s3                    "(cd /tmp ; (cd / ; pwd) ; pwd)"
 └─ s3                "cd /tmp ; (cd / ; pwd) ; pwd"
     │  cd /tmp
     ├─ s3            "cd / ; pwd"           → /
     │  pwd                                  → /tmp
     └─ exits
 still in the original folder
```

Two things were needed to make this work:

1. **Find the matching `)`, not the first one.** In `(a ; (b ; c) ; d)` the first `)` only brings the depth back to 1. The cut happens at the one that brings it to 0.
2. **An absolute path to the shell.** `argv[0]` is usually `"./s3"`, which means "`s3` in the *current* folder". A subshell that did `cd /tmp` and then started another subshell would look for `/tmp/s3`. So the very first thing `main` does is resolve it once, before any `cd` can happen:

   ```c
   char resolved_path[PATH_MAX];
   if (realpath(argv[0], resolved_path) != NULL)
       shell_path = resolved_path;
   else
       shell_path = argv[0];
   ```

   `realpath` turns `./s3` into the full path from `/`, sorting out `.`, `..` and symbolic links along the way. Its buffer has to be `PATH_MAX` bytes (from `<limits.h>`), because that's how much it assumes it can write.

`shell_path` is needed deep inside the pipeline code, so it's a global variable: defined once in `s3main.c` (`char *shell_path;`) and declared in `s3.h` as `extern char *shell_path;`. `extern` means "this exists, but it's defined in another file". Putting the definition itself in the header would create one copy per `.c` file and fail to link. Making it `static` would give each file its own private copy, and the pipeline code would see `NULL`.

---

# Wrapping up

## 11. Little C things that caught us out

| Mistake | What actually happens |
|---|---|
| `if (x = 5)` or `while (*p = ' ')` | assigns instead of comparing, so it's always true (and the `while` overwrites the whole string). Use `==` |
| `args[i] == ">"` | compares memory addresses, not text. Use `strcmp(...) == 0` |
| `strcmp` returns `0` for a match | so "equal" is `strcmp(a, b) == 0` |
| `' '` vs `" "` | a character vs a string's address |
| `child(*args, argsc)` | passes the first word, not the list. Each `*` goes down one level |
| `if (command_with_redirection)` | without brackets it's the function's address (always true), not a call |
| `sizeof(array)` inside a function | gives the size of a pointer (8), because arrays are passed as addresses |
| a non-`void` function with no `return` | the caller gets a random value |
| returning a local array | the memory is freed when the function returns. Our subshells received corrupted arguments until we cut in place instead |
| a buffer smaller than the function expects | `realpath` writes up to `PATH_MAX` bytes whatever size you give it |
| an extra `}` | still compiles if the braces balance, but moves code out of a loop |
| a missing `;` at the end of `s3.h` | the error is reported at the top of `s3.c` |
| `#include <s3.h>` | angle brackets only search system folders. Use quotes |
| a backup `.c` file in the folder | `gcc *.c` compiles it too, giving "multiple definition of `main`" |
| parsing before checking | `strtok` writes `'\0'` into the string, so later checks only see the first word |

`gcc -Wall` caught most of these before we ran anything. The returned-local-array one was the clearest example of why warnings matter: the program compiled and the symptom (`fgets failed` in a subshell) showed up somewhere completely different from the bug.

---

## 12. Testing

All run by hand in `./s3` on WSL.

| Input | Expected |
|---|---|
| (Enter) | new prompt |
| `whoami`, `pwd`, `ls -l`, `wc file` | same as Bash |
| `blahblah` | error, the shell keeps running |
| `exit` | quits first time |
| `echo hello > out.txt`, then `cat out.txt` | `hello` |
| `echo again >> out.txt` | `hello` then `again` |
| `grep June < file` | matching lines |
| `grep x < missing.txt` | `No such file or directory` |
| `cd /tmp`, `cd /`, `cd -`, `cd -` | `/tmp`, `/`, `/tmp`, `/` |
| `cd`, `cd nofolder`, `cd a b` | home, error, error (`lwd` unchanged) |
| `ls \| wc -l` | a count |
| `cat s3.c \| sort \| uniq \| wc -l` | a count (4 commands) |
| `tr a-z A-Z < s3.c \| grep INT \| sort \| wc -l` | a count |
| `ls -l \| sort > sorted.txt` | sorted listing in the file |
| `ls \| blahblah` | error, no hang |
| `yes \| head -1` | `y`, finishes straight away |
| `pwd ; whoami` | both |
| `blahblah ; echo still running` | error, then `still running` |
| `pwd ; cd /tmp ; pwd` | original folder, then `/tmp` |
| `echo hi > f.txt ; cat f.txt` | `hi` |
| `cd /tmp ; cd / ; cd - ; pwd` | `/tmp` |
| `(pwd)` | current folder |
| `(cd /tmp ; pwd) ; pwd` | `/tmp`, then the original folder |
| `(echo a ; echo b) \| wc -l` | `2` |
| `echo start ; (cd / ; ls) ; echo end` | start, root listing, end |
| `(blahblah) ; echo ok` | error, then `ok` |
| `((pwd))` | current folder |
| `(cd /tmp ; (pwd))` | `/tmp` |
| `(cd /tmp ; (cd / ; pwd) ; pwd) ; pwd` | `/`, `/tmp`, original folder |
| `(echo 1 ; (echo 2 ; echo 3) ; echo 4)` | 1 2 3 4 |
| `(echo hi` and `echo hi ) (` | unmatched brackets error |

---

## 13. Known limitations

- **Quotes aren't understood.** `echo "a b"` passes `"a` and `b"` as separate words, quote marks included.
- **Redirection operators need spaces** (`ls > f`, not `ls >f`). Pipes and `;` don't, because the line is split on those before it's split on spaces.
- **One redirection per command**, and words after the filename (`sort < in -r`) are dropped.
- **Only spaces separate words**, not tabs.
- **`||` and `&&` aren't supported.** `||` splits into an empty command.
- **`exit` inside a pipeline** (`ls | exit`) is caught by `launch_program`'s check only when it isn't in a pipeline. In a pipeline it's exec'd and fails like any unknown command.
- **`realpath(argv[0])`** assumes the shell was started with a path (like `./s3`). If it were installed in a `PATH` folder and started as just `s3`, `/proc/self/exe` would be more reliable.
- **Very long paths** are shortened in the prompt (safely, by `snprintf`).