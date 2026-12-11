# ELEC50014 Software Systems — Coursework Submission

This is the submission for **Qais Masri** and **Anay Gupta**'s Software Systems coursework at Imperial College London (Autumn term 2026–27).

## Contents

| Folder | Assignment | Done by |
|---|---|---|
| [`A1/`](A1/) | [Assignment 1: s3, a Bash-like shell in C](#s3-the-software-systems-shell) | Anay Gupta |
| [`A3/`](A3/) | [Assignment 3: smalloc and sfree, a memory allocator](#assignment-3-smalloc-and-sfree) | Qais Masri |

Each folder has its own `README.md` explaining what was built and how it works. Both are included in full below. The same document is also in `README.pdf`.

---

# Assignment 1: the software systems shell (s3)

**This submission is part of assignment 1: ELEC50014 Software Systems for Anay Gupta and Qais Masri**

s3 is a Bash-like shell written in C. We started as the seven core tasks from the brief (running programs, redirection, `cd`, pipes, batches, subshells and nested subshells), then added a set of extensions: quotes, wildcards, variables, `&&`/`||`, history, a line editor with arrow keys and tab completion, a custom prompt, signal handling and full job control.

While working on this assignment, I made notes of things that stumbled me or those I found interesting. They can be found in A1/notes.md. I have used those notes, some theory I have learnt in this module and the explanation of the functions in this README.

This assignment's README has four parts:

1. **[Using it](#1-using-it)**: what you can type.
2. **[The big picture](#2-the-big-picture)**: how a line travels through the code and how we use two structs to execute the shell implementation.
3. **[Background theory](#3-background-theory)**: the OS ideas that we observed in the implementation
4. **[How the code works](#4-how-the-code-works)**: a walkthrough of every function in `s3.c`, section by section, with the reasons behind the design.

At the end: a [worked example](#5-worked-example-one-line-end-to-end), a [map from tasks to functions](#6-which-functions-do-which-task), [testing](#7-testing), [things that caught us out](#8-things-that-caught-us-out) and [known limitations](#9-known-limitations).

```bash
gcc *.c -o s3
./s3
```

> Linux only (we used WSL): `fork`, `exec`, `pipe`, `termios` and process groups are Unix system calls. The build needs no extra libraries.

---

## 1. Using it

### Features

| Feature | Try this | Part |
|---|---|---|
| Run any program | `ls -l`, `cal -y`, `grep -n word file` | Task 1 |
| Redirection | `sort < in.txt > out.txt`, `ls >> log.txt` | Task 2 + extension |
| Error redirection | `ls nofile 2> err.txt`, `cmd > all.txt 2>&1` | extension |
| `cd` | `cd /tmp`, `cd` (home), `cd -` (back) | Task 3 |
| Pipes | `cat f \| sort \| uniq \| wc -l` | Task 4 |
| Batches | `pwd ; whoami ; date` | Task 5 |
| Subshells | `(cd /tmp ; ls) \| wc -l` | Task 6 |
| Nested subshells | `(cd /tmp ; (cd / ; pwd) ; pwd)` | Task 7 |
| Quotes | `echo "a   b"`, `cat "my file.txt"`, `echo 'a;b'` | extension |
| Wildcards | `ls *.c`, `echo ?.txt [ab].c` | extension |
| Variables | `export N=1 ; echo $N $? ~` | extension |
| Conditionals | `make && ./run`, `ls x \|\| echo missing` | extension |
| History | `history`, `!!`, `!3`, `!-2`, ↑ / ↓ | extension |
| Tab completion | `ech` + Tab, `cat mon` + Tab | extension |
| Custom prompt | `prompt '\u:\W\? > '` | extension |
| Job control | `sleep 30 &`, Ctrl+Z, `jobs`, `bg`, `fg %1` | extension |

### Keys

| Key | What it does |
|---|---|
| ↑ / ↓ | previous / next command from history |
| ← / →, Home / End | move the cursor |
| Backspace / Delete | delete before / under the cursor |
| Tab | complete a command or file name (lists choices if there are several) |
| Ctrl+A / Ctrl+E | start / end of the line |
| Ctrl+U | clear back to the start of the line |
| Ctrl+C | at the prompt: drop the line · while a program runs: stop it |
| Ctrl+Z | pause the running program |
| Ctrl+D | on an empty line: leave the shell |

### Built-in commands

| Command | Does |
|---|---|
| `cd [dir]` | change folder · `cd` = home · `cd -` = previous |
| `exit [n]` | leave with code `n` (warns once if jobs are stopped) |
| `history [n]` / `history -c` | list (the last `n`) / clear |
| `jobs` | list background and stopped jobs |
| `fg [%n]` / `bg [%n]` | bring a job to the front / let it run in the background |
| `export NAME=value` / `unset NAME` | set / remove an environment variable |
| `prompt [format]` | custom prompt · no format = back to the default |

### Prompt codes

`\u` user · `\h` host · `\w` folder (with `~`) · `\W` last part of the folder · `\t` time · `\?` last exit code, only if non-zero · `\!` history number · `\e` escape character (for colours) · `\n` new line · `\$` dollar · `\\` backslash.

Use single quotes when setting it, so the backslashes reach the shell: `prompt '\u:\W\? > '`.

---

## 2. The big picture

### How a line travels through the shell

```
main loop
 ├─ check_background_jobs()        report jobs that finished ("[1]+ Done")
 ├─ read_command_line()            prompt + line editor (or fgets if not a terminal)
 ├─ expand_history()               !! !n !-n
 ├─ add_history()
 └─ run_line(line)
      └─ split_batches        on  ;  and lone  &          → pieces, each maybe "background"
           └─ run_and_or      on  &&  ||                  → parts, run depending on $?
                └─ run_command
                     └─ split_pipe   on  |                → stages
                          ├─ one built-in on its own → run_builtin_in_shell()   (no fork)
                          └─ otherwise → launch_program_with_pipes()
                                           for each stage: fork
                                             child: setup_child → connect_pipes →
                                                    subshell?  exec_subshell()  (re-run s3)
                                                    otherwise  apply_redirections → builtin or child() → execvp
                                           parent: add_job → foreground_job() or "[1] 1234"
```

All three splitting steps skip separators that are inside brackets or quotes. So `(a ; b) | c` and `echo "x;y"` are split in the right places.

There's **one route for everything**. A line with no `;` is a batch of one, a part with no `&&` is a list of one, and a command with no `|` is a pipeline of one. That's why I removed a separate "launch a plain command" or "launch a subshell" function: `launch_program_with_pipes` handles all of them.

### The two structs

```c
typedef struct {
    char *args[MAX_ARGS];          // the words, NULL-terminated, ready for execvp
    int   argsc;
    char  store[MAX_WORDS_STORE];  // where the words actually live
    int   store_used;
    char *in_file, *out_file;      // <   >  >>
    int   append;                  // 1 for >>
    char *err_file;                // 2>
    int   err_to_out;              // 2>&1
} Command;
```
A **`Command`** is one command after parsing: its words, plus every redirection that was found. The words are *copied* into `store` rather than cut out of the original line (as `strtok` did), because quote removal, `$VAR` expansion and wildcard expansion can all change a word's length. `args[]` points into `store`, so a `Command` contains everything a child needs to run, including after `fork`.

```c
typedef struct {
    int   id;                // job number shown to the user (0 = free slot)
    pid_t pgid;              // the job's process group
    pid_t pids[MAX_CMDS];    // one per process; 0 once it has finished
    int   npids, alive;      // how many processes / how many still running
    int   stopped, reported; // paused by Ctrl+Z? already told the user?
    int   last_status;       // wait status of the LAST process (a pipeline's result)
    char  text[MAX_LINE];    // the command as typed, for "[1]+ Stopped ..."
} Job;
```
A **`Job`** is everything started from one piece of a line: a command, a pipeline or a subshell. The shell keeps a table of them (`jobs[MAX_JOBS]`) so `jobs`, `fg` and `bg` can find them later.

### Files

| File | Contents |
|---|---|
| `s3main.c` | `main`: resolves the shell's own path, sets up, then either runs one line (subshell mode) or loops |
| `s3.h` | includes, constants, the `Command` and `Job` structs, enums, every function declaration |
| `s3.c` | everything else, in labelled sections (start-up, prompt, line editor, parsing, splitting, running, launching, job control, history, built-ins), in the same order as section 4 below |

Helper functions that only `s3.c` uses are `static`, so they're private to that file and aren't declared in the header.

---

## 3. Background theory

<details>
<summary><b>The kernel and system calls</b></summary>

The kernel is the only code allowed to touch hardware. The CPU enforces this with **kernel mode** (anything goes) and **user mode** (normal programs, including the shell). To open a file or start a program, a program makes a **system call**: a controlled jump into the kernel, which checks the request, does the work and returns a result. 

Most system calls return `-1` on failure and set `errno`. `perror()` turns `errno` into a readable message, so it's only used straight after a system call has failed.

</details>

<details>
<summary><b>Processes: fork, exec, wait</b></summary>

- **`fork()`** makes a copy of the process. It returns `0` in the child, the child's PID in the parent, and `-1` on failure. The child gets copies of the memory (copy-on-write) and of the file descriptor table.
- **`execvp()`** replaces the program but keeps the process. It never returns if it succeeds, it **keeps the file descriptor table**, and the kernel copies its argument array onto the new program's stack, where `main` receives it as `argc`/`argv`.
- **`waitpid()`** collects a finished child, so it doesn't stay a zombie, and returns its status: `WEXITSTATUS` gives the exit code, `WIFSIGNALED`/`WTERMSIG` tell you if a signal killed it, and `WIFSTOPPED` tells you if it was paused (with `WUNTRACED`).

</details>

<details>
<summary><b>File descriptors, dup2 and pipes</b></summary>

Each process has a table of numbered slots: 0 is stdin, 1 is stdout, 2 is stderr, and 3 onwards is whatever gets opened next. A file descriptor is just a slot number: an index, not an address.

`dup2(old, new)` makes slot `new` point wherever `old` points. Programs simply read slot 0 and write slot 1, so rewiring those slots in a child before `exec` redirects the program without it knowing. Because exec keeps the table, that's the basis of both redirection and pipes.

`pipe(fd)` creates a buffer in the kernel with a read end (`fd[0]`) and a write end (`fd[1]`). A reader only sees end-of-input once **every** write end is closed, in every process.

</details>

<details>
<summary><b>Signals, process groups and the terminal</b></summary>

- Ctrl+C sends **`SIGINT`**, Ctrl+Z sends **`SIGTSTP`**, and **`SIGCONT`** resumes a stopped process.
- A **process group** is a set of processes that can be signalled together with `kill(-pgid, sig)` (the negative number means "the whole group").
- The terminal sends keyboard signals to its **foreground process group**. `tcsetpgrp()` chooses which group that is.
- A process that *ignores* a signal (`SIG_IGN`) keeps ignoring it after `exec`. That matters in `setup_child`.

</details>

---

## 4. How the code works

The sections below follow the order of `s3.c`.

### 4.1 `main` and start-up (`s3main.c`, `init_shell`, `exit_shell`)

**`main`** does three things before anything else:

1. **Finds its own path** with `realpath(argv[0], ...)` into a `PATH_MAX` buffer and stores it in the global `shell_path`. Subshells re-run this exact program. A relative `./s3` would be looked up from the *subshell's* folder after a `cd`, so it's turned into an absolute path once, before any `cd` can happen. (`realpath` assumes the buffer is `PATH_MAX` bytes and doesn't check, so a smaller buffer would overflow.)
2. **`init_lwd`** fills `lwd` (last working directory) for `cd -`.
3. **`init_shell(argc)`**.

Then it picks one of two modes:

| Started as | `argc` | Mode |
|---|---|---|
| `./s3` (by a person) | 1 | loop: background check → prompt → history → `run_line` |
| `s3 "cd /tmp ; ls"` (by our own subshell code) | 2 | copy `argv[1]` into `line` with `strncpy` (then add the `'\0'` ourselves, because `strncpy` doesn't when it truncates), `run_line` once, `return last_status` |

Returning `last_status` means the subshell's exit code reaches its parent, so `(exit 3) ; echo $?` prints 3.

**`init_shell`** records `shell_pid` and decides whether this is the **interactive** shell: `argc == 1` *and* stdin is a terminal (`isatty`). Only that shell does job control, raw-mode editing and history files. A subshell, or a shell reading a script from a pipe, just runs commands. For the interactive shell it:

- waits until it's in the foreground (`tcgetpgrp`, otherwise sends itself `SIGTTIN`)
- **ignores** `SIGINT`, `SIGQUIT`, `SIGTSTP`, `SIGTTIN` and `SIGTTOU`, so Ctrl+C and Ctrl+Z never kill or pause the shell itself
- puts itself in its own process group (`setpgid`) and takes the terminal (`tcsetpgrp`)
- saves the terminal settings (`tcgetattr`) to restore later
- loads the history file

**`signal_job`** sends a signal to a whole job. In the interactive shell it's `kill(-pgid, sig)`. Otherwise (no process groups) it loops over the job's pids.

**`exit_shell`** is the one exit point. In the interactive shell it first sends `SIGHUP` then `SIGCONT` to every remaining job (a stopped job has to be running to receive the hang-up), like Bash. It's also used by `exit`, Ctrl+D and end-of-input.

### 4.2 The prompt

| Function | How it works |
|---|---|
| `prompt_append` | adds text to the prompt buffer, never past `MAX_PROMPT_LEN` |
| `display_dir` | `getcwd`, then if it starts with `$HOME` (and the next character is `/` or the end, so `/home/anaybackup` doesn't match `/home/anay`) replaces that part with `~` |
| `expand_prompt` | walks a format string; plain characters are copied, and `\u \h \w \W \t \! \? \e \n \$ \\` are replaced (user from `$USER`, falling back to `getpwuid`; host from `gethostname`, cut at the first `.`; time from `strftime`) |
| `construct_shell_prompt` | custom format if one was set with `prompt`; otherwise the coloured default if **stdout is a terminal**; otherwise the original plain `[/path s3]$`, so piped test output isn't full of colour codes |
| `read_command_line` | interactive: the line editor (Ctrl+D on an empty line prints `exit` and leaves). Otherwise: print the prompt, `fflush`, `fgets`. End of input leaves through `exit_shell` instead of printing an error. Only removes the last character if it really is `\n` (the original code always removed one, which cut off a real character when the input didn't end in a newline) |

The default format is `[\e[1;32m\u@\h\e[0m \e[1;34m\w\e[0m s3\e[1;31m\?\e[0m]$ `: green user@host, blue folder, and the exit code in red, which only appears when the last command failed.

### 4.3 The line editor

A terminal normally works in **canonical mode**: it collects a whole line, handles Backspace itself, and only hands it over when Enter is pressed. To handle arrows and Tab, the shell has to see every key press.

- **`enable_raw_mode`** copies the saved settings and switches off `ICANON` (line buffering), `ECHO` (we draw the characters ourselves), `ISIG` (so Ctrl+C at the prompt arrives as character 3 instead of a signal), `IEXTEN` and `IXON`/`ICRNL`. `VMIN = 1` means "return after every byte". Raw mode is **only on while typing**: `disable_raw_mode` runs before any command, otherwise programs like `cat` would get raw input.
- **`redraw_line`** redraws the whole line after each key: `\r` (go to the start of the line), the prompt, the text, `\033[K` (clear the rest of the line), then `\033[nD` to move the cursor back `n` places if it isn't at the end. Redrawing everything is simpler and less error-prone than tracking what changed.
- **`read_line_interactive`** is the key loop. It keeps `len` (characters in the buffer) and `pos` (cursor position):
  - ordinary character → `memmove` the rest of the line right by one and insert it
  - Backspace/Delete → `memmove` left
  - **escape sequences**: arrow keys arrive as three bytes, e.g. `ESC [ A` for ↑. It reads the next two bytes (and a third for `ESC [ 3 ~`, Delete) and acts on them
  - **↑ / ↓**: `hist_index` starts one past the newest entry (meaning "the line being typed"). The first ↑ saves what you'd typed into `saved`, so ↓ can bring it back
  - Ctrl+C prints `^C`, empties the line and sets `last_status = 130`. Ctrl+D on an empty line returns `-1`, which means "leave"

**Tab completion:**
- **`complete_word`** finds the start of the word under the cursor (going back to a space or one of `;|&()<>`). If only spaces lie between that word and the start of the line or a separator, it's a **command name**, so it calls `gather_commands`. Otherwise it calls `gather_files`.
- **`gather_commands`** adds built-in names, then searches every folder in `$PATH` (split on `:`) with `opendir`/`readdir`, keeping entries that match the prefix and are executable regular files (`access(X_OK)` + `stat`). It checks the prefix *before* calling `stat`, so only matching names are examined. That matters in WSL, where `PATH` includes large Windows folders.
- **`gather_files`** separates the word into a folder part and a name prefix (`src/ma` → search `src`, match `ma`), expands a leading `~`, skips `.` and `..`, and skips hidden files unless the prefix starts with `.`.
- **`add_completion`** stores each candidate once (the same program can be in two `PATH` folders).
- Back in `complete_word`: it finds how far all the candidates agree (their **longest common prefix**) and inserts the part not yet typed. Spaces, quotes and backslashes in names get a `\` added, so `space name.txt` becomes `space\ name.txt` and stays one word. One match gets a `/` (folder) or a space (file) added. If several match and nothing new can be inserted, it lists them under the line, and the next redraw puts the prompt back.

### 4.4 Parsing one command (`parse_command` and helpers)

This replaces the original `strtok` version. `strtok` splits at every space, so it can't support quotes, and it cuts the line in place, so a word can't get longer (which `$HOME` expansion needs).

**`parse_command(line, &cmd)`** resets the struct, then loops: skip spaces, and if the next thing is `<`, `>` or `2>`, call `parse_redirection`; otherwise call `read_word`. After each word it decides what to do with it:

- the word is empty and had no quotes (e.g. `$UNSET`) → dropped, like Bash (but `""` is kept as an empty argument)
- it has an unquoted wildcard → `add_glob_matches`
- otherwise → `add_arg`

At the end it sets `args[argsc] = NULL`, because `execvp` needs the list to end with `NULL`.

**`read_word`** reads one character at a time and keeps track of `quote`: the quote character it's currently inside, or 0.

| Character | Outside quotes | Inside `"..."` | Inside `'...'` |
|---|---|---|---|
| space, `<`, `>` | **ends the word** | kept | kept |
| `'` or `"` | starts a quoted section (quote mark not kept) | `"` ends it | `'` ends it |
| `\x` | `x` taken literally | only for `\"` `\\` `\$` | kept as typed |
| `$NAME` | expanded | expanded | kept as typed |
| `~` at the start of the word | your home folder | kept | kept |
| `*` `?` `[` | sets `has_glob` | kept | kept |

If the line ends while still inside a quote, it reports `unmatched "` and the command doesn't run. Because `<` and `>` end a word, `sort<in>out` works without spaces.

**`emit`** adds one character to the word in `store`, and also builds a second copy, `pat`, for `glob()`. In `pat`, a wildcard character that came from *inside quotes* gets a backslash in front. So in `"*".c`, the `*` is matched literally while unquoted wildcards still work. Both copies are bounds-checked, giving `command too long` instead of overflowing.

**`expand_variable`** handles `$?` (last exit code), `$$` (the shell's PID), `${NAME}` and `$NAME` (letters, digits, `_`), using `getenv`. It returns 1 if it expanded something, 0 if this `$` is just a character (e.g. `$5` or a `$` at the end), and -1 on errors like an unclosed `${`. Expanded values are emitted as *quoted* text, so a value containing `*` isn't wildcard-expanded.

**`add_glob_matches`** calls `glob(pattern)`. If anything matches, it **removes the literal word** from `store` (by moving `store_used` back to where the word started), copies each match into `store` and adds it to `args`, then frees the results with `globfree`. Copying means the `Command` doesn't depend on `glob`'s memory. If nothing matches, the word is kept as typed (`echo *.xyz` prints `*.xyz`, like Bash). `glob` sorts the names alphabetically.

**`parse_redirection`** recognises `2>&1` (sets `err_to_out`), `2>`, `>>`, `>` and `<`, skips spaces, and reads the file name with `read_word`, so `> "my file.txt"` works. If there's no file name, it reports a syntax error. Any number of redirections are allowed, anywhere in the command, and words after a file name stay arguments (`sort < in -r` keeps the `-r`).

### 4.5 Splitting a line (`split`, `split_and_or`, subshell helpers)

**`split(line, separator, pieces, background)`** is the bracket- and quote-aware splitter from Task 6. This has been extended further:
- **`skip_quoted`** jumps over a quoted section (handling `\"` inside double quotes), so `;` or `|` inside quotes is ignored. It also reports unmatched quotes.
- A backslash skips the next character.
- `depth` goes up on `(` and down on `)`. If it goes **below 0**, there's a `)` with no `(`, so it stops. If it isn't 0 at the end, it reports `unmatched brackets` and returns -1.
- **`is_separator`** decides whether this character counts:
  - for `'|'`: a `|` that isn't part of `||`
  - for `';'`: a `;`, or a lone `&` that isn't part of `&&`, `2>&1` or `&>`
- At a separator, it writes `'\0'` and the next piece starts after it. For a `&`, the piece just finished is marked in `background[]`. That's how `sleep 5 & echo hi` becomes two pieces, the first one running in the background.

`split_pipe` and `split_batches` are one-line wrappers, which keeps all the splitting rules in one place.

**`split_and_or`** walks the line the same way (skipping quotes, tracking depth) and splits on `&&` or `||` at depth 0, recording in `joiners[]` how each part connects to the previous one. An empty side (`&& ls`) is a syntax error.

**`is_subshell`** checks whether the first non-space character is `(`. Looking for `(` anywhere would be wrong, since `echo (hi)` isn't a subshell.

**`open_subshell(piece, &rest)`** removes the outer brackets **in place**: it skips the spaces and the `(`, then uses a depth counter (starting at 1, skipping quotes) to find the **matching** `)`. It writes `'\0'` there and returns a pointer to the contents. `rest` points to whatever comes after the `)`, so `(a ; b) > out.txt` can be redirected. Cutting in place means nothing is copied into a local array. An earlier version returned a local array, which was freed when the function returned, and the subshell received garbage.

### 4.6 Running a line

**`run_line`** → `split_batches` → **`launch_program_batched`**, which calls `run_and_or` for each piece. It doesn't check results between pieces, so `;` runs everything regardless (Task 5).

**`run_and_or`** first copies the piece to `text` (for job messages, before splitting writes `'\0'`s into it), then calls `split_and_or`. It runs the first part, then each later part only if its joiner allows it: `&&` needs `last_status == 0`, `||` needs anything else. A skipped part doesn't change `last_status`, so `false && echo a || echo b` prints `b`, as in Bash.

An `&&`/`||` list ending in `&` has to go to the background *as a whole*. The simplest correct way is to wrap it in brackets (`"(" + text + ")"`) and launch it as a background subshell. That reuses the subshell code instead of adding new logic.

**`run_command`** handles one part:
1. skips leading spaces (an empty part does nothing)
2. saves a trimmed copy as `text`
3. `split_pipe`
4. if there's **one stage and it's not a subshell**, parses it: an empty command does nothing, and a **built-in** in the foreground runs **inside the shell** through `run_builtin_in_shell`, because `cd`, `exit`, `export` and `fg` must change *this* process
5. everything else goes to `launch_program_with_pipes`

**`run_builtin_in_shell`** lets built-ins be redirected (`history > h.txt`). If there are redirections, it saves fds 0–2 with `dup`, applies the redirections, runs the built-in, flushes `stdout`/`stderr` (so the buffered output goes to the file, not to the screen afterwards), then restores the fds with `dup2` and closes the saved copies.

### 4.7 Launching processes

**`launch_program_with_pipes(stages, n, background, text, lwd)`** is the only function that forks (apart from the subshell exec in the child). It's the Task 4 loop, extended:

```
read_in = -1                         // read end of the previous pipe (-1 = none yet)
for each stage i:
    not a subshell → parse_command now (syntax errors stop the loop before any fork)
    not the last   → pipe(fd)
    fflush(stdout)                   // see below
    fork
      CHILD:  setup_child(pgid, foreground)
              connect_pipes(read_in, last ? NULL : fd)
              subshell?  exec_subshell(stage)            never returns
              apply_redirections(&cmd)                   after the pipes, so a file wins
              built-in?  exit(run_builtin(...))          e.g.  history | grep ls
              child(args)                                execvp, never returns
      PARENT: setpgid(child, pgid)                       first child's pid becomes the job's pgid
              remember the pid
              close(read_in)                             the child has its own copy
              close(fd[FD_WRITE]); read_in = fd[FD_READ] the next stage reads from here
add_job(...)
background ? print "[id] pgid" : foreground_job(job)
```

The ideas behind it:
- **`fflush(stdout)` before `fork`.** `printf` holds output in a buffer. Without flushing, the child gets a copy of that buffer, and the text can be printed twice or in the wrong order. We saw this with `sleep 1 & echo hi`.
- **Pipes first, then files.** A file redirection overrides the pipe, so `ls > f | wc` sends `ls`'s output to `f` and `wc` reads nothing, as in Bash (the brief's "how `>` breaks the data stream").
- **Closing every unused pipe end** in the parent and the child is what stops `wc` waiting forever, and lets `yes | head -1` finish.
- **Built-ins in a pipeline** run in the child, so `history | grep cd` and `jobs | cat` work. (`cd` there only affects that child, as in Bash.)
- **If the loop stops early** (a syntax error in a later stage, or a failed `fork`), it still waits for the processes it *did* start, so none become zombies.
- If the job table is full, it reports `too many jobs` and waits for those pids directly.

**`connect_pipes(read_in, next_pipe)`**: if `read_in != -1`, `dup2` it onto stdin and close it. If `next_pipe` isn't `NULL`, `dup2(next_pipe[FD_WRITE], stdout)` and close **both** ends. Closing the unused read end matters: a writer holding the read end of its own pipe never gets `SIGPIPE`, so `yes | head` would never finish. `read_in` is an `int` (one fd from the previous pipe), and `next_pipe` is an `int *` (both fds of the next pipe, because both need closing). Each has its own "none" value: `-1` and `NULL`.

**`redirect_fd(file, flags, target)`** opens the file (`0644` permissions if it's created), `dup2`s it onto 0, 1 or 2, and closes the original. **`apply_redirections`** applies `<`, then `>`/`>>` (`O_APPEND` or `O_TRUNC`), then `2>`, then `2>&1` (`dup2(1, 2)`: stderr goes wherever stdout now goes). It returns -1 if a file can't be opened, so the child exits with 1, or a built-in in the shell isn't run.

**`child(args, argsc)`** calls `execvp(args[0], args)`. If that returns, it failed, so it prints `s3: name: reason` and exits with **127** (Bash's code for "command not found").

**`exec_subshell(piece)`** runs in the child. It calls `open_subshell`, parses whatever follows the `)` as redirections only (any words there are a syntax error), applies them, then `execvp(shell_path, {shell_path, contents, NULL})`. Input and output need no special handling: the child's fds are already connected to the pipe or file before the exec, and the new shell and everything it runs inherit them.

**`setup_child(pgid, foreground)`** runs first in every child:
- interactive shell only: `setpgid` into the job's group (the first child starts a new group with its own pid), and if it's a foreground job, `tcsetpgrp` to give the group the terminal. This happens *before* the signals are reset, because `tcsetpgrp` from a background group would otherwise trigger `SIGTTOU`.
- resets `SIGINT`, `SIGQUIT`, `SIGTSTP`, `SIGTTIN` and `SIGTTOU` to `SIG_DFL`. **Ignored signals stay ignored through `exec`**, so without this reset nothing started from the shell could be stopped with Ctrl+C.

The parent *also* calls `setpgid` for each child. After `fork` we can't know which process runs first, and doing it in both avoids that race.

### 4.8 Job control

| Function | How it works |
|---|---|
| `next_job_id` | the smallest job number not in use |
| `add_job` / `remove_job` | fill a free slot (`id == 0`) with the pgid, pids, counts and text / set `id = 0` |
| `update_job_status(pid, status)` | finds the job containing `pid`. Stopped → `stopped = 1`. Exited or killed → set that pid to 0, `alive--`, and if it's the **last** process in the pipeline, keep its status (a pipeline's result is its last command's) |
| `status_to_code` | exit code, or `128 + signal` if killed (130 for Ctrl+C, 148 for a stop) |
| `wait_for_job` | loops `waitpid(-1, &status, flags)` until the job has no live processes or is stopped, sending each result to `update_job_status`. Using `-1` means a background job finishing during the wait gets recorded too. `EINTR` → try again; `ECHILD` → nothing left to wait for |
| `foreground_job(job, resume)` | gives the job the terminal, sends `SIGCONT` if resuming (`fg`), waits, takes the terminal back and **restores the terminal settings** (a program like `less` may have changed them). Stopped → prints `[1]+ Stopped …`, status 148, and the job stays in the table. Finished → sets `last_status`, prints a newline after Ctrl+C, removes the job |
| `check_background_jobs` | before each prompt: `waitpid(-1, …, WNOHANG)` collects anything finished without blocking, then prints `[n]+ Done …` and removes those jobs, or `Stopped` once for a job paused in the background |
| `find_job` | `%n` or `n`, or the newest job if none is given |

Two details matter here:
- **`flags` includes `WUNTRACED` only in the interactive shell.** That's how it notices Ctrl+Z. A *subshell* must not use it: the subshell is paused along with its children, and when everything resumes it would receive the child's old "stopped" report, conclude the command had finished, and move on.
- **`reap()` from the starter code is no longer used.** `wait(NULL)` collects *any* child, so with background jobs running it would collect the wrong one. It's left in the header with a comment explaining why.

### 4.9 History

- **`remember`** adds a `strdup` (a `malloc`'d copy) to the `history` array. When the array is full, it frees the oldest entry and shifts the rest down with `memmove`.
- **`load_history`** builds `~/.s3_history` from `$HOME`, reads it line by line with `fgets`, removes the newlines, and remembers each line.
- **`add_history`** skips blank lines and exact repeats of the last command, remembers the line, and in the interactive shell appends it to the file. So history survives a crash, not just a clean exit.
- **`expand_history`** returns straight away if there's no `!`. Otherwise it builds a new line, replacing `!!` (the last command), `!n` (command `n`) and `!-n` (`n` commands ago, parsed with `strtol`), except inside single quotes. A missing entry prints `!99: event not found`, and the line isn't run. If anything was replaced, the expanded line is printed before it runs, as in Bash. History numbers are positions in the current list, starting at 1.

### 4.10 Built-ins

**`is_builtin`** checks the name against the `builtin_names` list, which tab completion also uses. **`run_builtin`** calls the matching function and returns its exit status.

| Built-in | How it works |
|---|---|
| `run_cd` | the Task 3 logic (`cd` → `$HOME`, `cd -` → `lwd`, too many arguments → error), now returning 0 or 1 so `cd x && ls` works. `getcwd` runs **before** `chdir` and `strcpy(lwd, …)` **after** it succeeds. For `cd -`, `dest` *is* `lwd`, so it has to be read before it's overwritten |
| `builtin_exit` | `exit n`, or the last status by default. With stopped jobs it warns the first time (`warned_stopped`), then exits through `exit_shell` |
| `builtin_history` | numbered list (`%5d`), last `n`, or `-c` to free everything and empty the file |
| `builtin_jobs` | collects finished jobs first (`WNOHANG`), then lists them in job-number order as Running, Stopped or Done, and removes the Done ones |
| `builtin_fg_bg` | refuses to run in a child (`getpid() != shell_pid`), because only the shell can wait for its jobs. `fg` prints the command and calls `foreground_job(job, 1)`. `bg` clears `stopped`, sends `SIGCONT` and prints `[n]+ text &` |
| `builtin_export` | `NAME=value` → temporarily splits at `=` and calls `setenv`, which children inherit through exec. No arguments → prints `environ` |
| `builtin_unset` | `unsetenv` for each name |
| `builtin_prompt` | joins its arguments into `prompt_format` (empty = back to the default) |

---

## 5. Worked example: one line, end to end

```
[anay@AnayGupta ~ s3]$ (cd /tmp ; ls *.txt) | sort > out.txt && echo done &
```

1. **`read_line_interactive`** returns the line. There's no `!`, so `expand_history` leaves it alone. `add_history` saves it.
2. **`split_batches`**: the `;` is inside brackets, so it's ignored. The final `&` is a lone `&`, so there's **one piece** marked **background**.
3. **`run_and_or`** splits on `&&` and finds two parts. Since the piece is backgrounded and has more than one part, it wraps the whole thing as `"((cd /tmp ; ls *.txt) | sort > out.txt && echo done)"` and launches it as **one background subshell job**. The shell prints `[1] 4021` and shows the prompt again.
4. **The subshell child** (`exec_subshell`) removes the outer brackets and runs `execvp(shell_path, {shell_path, "(cd /tmp ; ls *.txt) | sort > out.txt && echo done", NULL})`.
5. **The new s3** starts with `argc == 2`, so it's not interactive: no prompt, no job control. `run_line` → one piece → `run_and_or` gives two parts.
6. **Part 1** → `run_command` → `split_pipe` gives two stages: `(cd /tmp ; ls *.txt)` and `sort > out.txt`.
   - Stage 1 is a subshell. Its child gets `connect_pipes(-1, fd)` (stdout → pipe), then `exec_subshell` starts a **third** s3 with `cd /tmp ; ls *.txt`. That one runs `cd` as a built-in in itself, then parses `ls *.txt`: `*.txt` is unquoted, so `glob` replaces it with the `.txt` files **in `/tmp`**. `ls` runs and writes into the pipe it inherited.
   - Stage 2 is parsed as `args = {"sort"}`, `out_file = "out.txt"`. Its child gets `connect_pipes(read_end, NULL)` (stdin ← pipe), then `apply_redirections` (stdout → `out.txt`, created in the **original** folder, because the `cd` happened in the third shell), then `execvp("sort")`.
   - The second shell waits for both. `last_status` = `sort`'s exit code (0).
7. **Part 2**: the joiner is `&&` and `last_status == 0`, so `echo done` runs.
8. The second shell returns 0 and exits. Back in the interactive shell, before the next prompt, `check_background_jobs` collects it and prints `[1]+ Done (cd /tmp ; ls *.txt) | sort > out.txt && echo done`.

---

## 6. Which functions do which task

| Task / extension | Main functions |
|---|---|
| 1 Basic commands | `launch_program_with_pipes` (pipeline of one), `child`, `builtin_exit` |
| 2 Redirection | `parse_redirection`, `apply_redirections`, `redirect_fd` |
| 3 `cd` + prompt | `run_cd`, `init_lwd`, `construct_shell_prompt`, `display_dir` |
| 4 Pipes | `split_pipe`, `launch_program_with_pipes`, `connect_pipes` |
| 5 Batches | `split_batches`, `launch_program_batched`, `run_line` |
| 6 Subshells | `split`, `is_subshell`, `open_subshell`, `exec_subshell`, `main` (argc mode) |
| 7 Nesting | depth counters in `split`/`open_subshell`, `realpath` in `main` |
| Quotes | `read_word`, `skip_quoted`, `emit` |
| Wildcards | `add_glob_matches`, the `pat` copy built by `emit` |
| Variables / `~` | `expand_variable`, `read_word`, `builtin_export`, `builtin_unset` |
| `&&` / `\|\|` / exit codes | `split_and_or`, `run_and_or`, `status_to_code`, `update_job_status` |
| History | `remember`, `load_history`, `add_history`, `expand_history`, `builtin_history` |
| Line editor / Tab | `read_line_interactive`, `enable_raw_mode`, `redraw_line`, `complete_word`, `gather_commands`, `gather_files` |
| Custom prompt | `expand_prompt`, `prompt_append`, `builtin_prompt` |
| Signals | `init_shell`, `setup_child` |
| Job control | `add_job`, `wait_for_job`, `foreground_job`, `check_background_jobs`, `builtin_jobs`, `builtin_fg_bg`, `signal_job` |

---

## 7. Testing

Non-interactive behaviour was tested by piping commands into `./s3`. The interactive features were tested by running the shell in a **pseudo-terminal** from a script, so arrow keys, Tab, Ctrl+C, Ctrl+Z, `fg` and `bg` behaved exactly as if someone were typing.

<details>
<summary><b>Core tasks</b></summary>

| Input | Expected |
|---|---|
| (Enter) | new prompt |
| `whoami`, `ls -l`, `wc file` | same as Bash |
| `blahblah` | `s3: blahblah: No such file or directory`, keeps running |
| `echo hi > o.txt ; cat o.txt` / `echo again >> o.txt` | `hi` / appended |
| `grep June < months.txt` | matching lines |
| `cd /tmp ; cd / ; cd - ; pwd` | `/tmp` |
| `cd nofolder`, `cd a b` | errors, folder unchanged |
| `cat f \| sort \| uniq \| wc -l` | a count |
| `yes \| head -1` | `y`, finishes straight away |
| `ls \| blahblah` | error, no hang |
| `(cd /tmp ; pwd) ; pwd` | `/tmp`, then the original folder |
| `(echo a ; echo b) \| wc -l` | `2` |
| `(cd /tmp ; (cd / ; pwd) ; pwd) ; pwd` | `/`, `/tmp`, original |
| `(echo 1 ; (echo 2 ; echo 3) ; echo 4)` | 1 2 3 4 |
| `(echo hi`, `echo hi ) (` | `unmatched brackets` |
| `ls >` | `missing file name after redirection` |

</details>

<details>
<summary><b>Extensions</b></summary>

| Input | Expected |
|---|---|
| `echo "a   b" c` | `a   b c` |
| `echo "a;b" "x\|y" "p > q"` | printed as is |
| `echo 'single $HOME' "double $HOME"` | `single $HOME double /home/…` |
| `echo a"b c"d` | `ab cd` |
| `echo "unclosed` | `unmatched "` |
| `cat "space name.txt"` | opens the one file |
| `sort<months.txt>s.txt` | works without spaces |
| `sort < months.txt > sorted.txt` | both at once |
| `ls nofile 2> err.txt` / `… > both.txt 2>&1` | error in the file / both in the file |
| `(echo a ; echo b) > sub.txt` | redirected subshell |
| `echo *.c "*.c"` / `echo *.nomatch` | `a.c b.c *.c` / `*.nomatch` |
| `echo ~ ~/x` | home folder |
| `export X=7 ; echo $X ${X}y` / `unset X` | `7 7y` / empty |
| `false ; echo $?` / `blahblah ; echo $?` | `1` / `127` |
| `false && echo no \|\| echo yes` | `yes` |
| `(exit 3) ; echo $?` | `3` |
| `&& ls` | syntax error |
| `history`, `!!`, `!1`, `!-2`, `!99` | list, repeats, `event not found` |
| `history \| grep echo`, `history > h.txt` | built-ins in a pipe / redirected |
| ↑ then Enter | previous command runs again |
| `echo abc`, ←←, `X`, Enter | `aXbc` |
| `ech` + Tab, `cat mon` + Tab, `ls s` + Tab | `echo `, `cat months.txt `, list of matches |
| `sleep 10`, Ctrl+C, `echo $?` | back at once, `130`, shell still running |
| `sleep 30`, Ctrl+Z, `jobs`, `bg`, `jobs`, `fg`, Ctrl+C | Stopped → Running → front → gone |
| `sleep 30 \| cat`, Ctrl+Z, `fg`, Ctrl+C | whole pipeline paused / killed |
| `(sleep 30 ; echo x)`, Ctrl+C | whole subshell killed, `x` never printed |
| `sleep 0.5 &`, wait, Enter | `[1]+ Done sleep 0.5` |
| `sleep 0.2 & echo same-line` | `[1] pid` printed before `same-line` |
| `exit` with a stopped job | warning, second `exit` leaves |
| `prompt '\u:\W\? > '`, `false` | `anay:~ > `, then `anay:~ 1 > ` |
| Ctrl+D on an empty line | shell exits |
| `ps` afterwards | no zombie processes |

</details>

---

## 8. Things that caught us out

| What | Why it bit us |
|---|---|
| `if (x = 5)`, `while (*p = ' ')` | assignment, not comparison: always true, and the `while` overwrote the whole string |
| `args[i] == ">"` | compares addresses. Text needs `strcmp(...) == 0` |
| `strcmp` returns 0 for a match | so "equal" is `== 0` |
| `' '` vs `" "` | a character vs a string's address |
| `child(*args, argsc)` | passed one word instead of the list |
| `if (some_function)` with no `()` | the function's address: always true |
| `sizeof(array)` inside a function | arrays arrive as pointers, so it gives 8 |
| returning a local array | freed on return. Subshells received garbage until `open_subshell` cut in place instead |
| a buffer smaller than the function assumes | `realpath` writes up to `PATH_MAX` regardless |
| an extra `}` | still compiled, but moved the parent's pipe-closing code out of the loop |
| missing `;` at the end of `s3.h` | the error appeared at the top of `s3.c` |
| `#include <s3.h>` | angle brackets skip your own folder |
| a backup `.c` file in the folder | `gcc *.c` compiled it too: two `main`s |
| parsing before checking | parsing writes `'\0'`s into the string, so later checks saw only the first word |
| leading spaces after a split | `" cd /tmp"` didn't match `cd` |
| `perror` without a failed system call | printed a stale `errno`: `: Success`, `: Invalid argument` |
| `printf` then `fork` | the child inherited the unprinted buffer: duplicated or out-of-order output |
| ignoring a signal in the shell | stays ignored after `exec`, so every child has to reset it |
| `wait(NULL)` with background jobs | collects *any* child, including the wrong one |
| `WUNTRACED` in a subshell | a paused child looked finished |

`gcc -Wall` caught most of the C mistakes before we ran anything.

---

## 9. Known limitations

- Editing a line long enough to wrap onto a second screen line redraws messily. Multi-byte characters (e.g. accented letters) can confuse the cursor position.
- Tab can't complete a word that already contains an escaped space (completing `spa` → `space\ name.txt` works).
- `cmd 2>&1 > f` behaves like `cmd > f 2>&1`. Bash applies redirections left to right, so its result differs.
- Only `<`, `>`, `>>`, `2>` and `2>&1`: no `&>`, `>&2` or here-documents (`<<`).
- `$VAR` values aren't split into several words or wildcard-expanded, and redirection file names aren't wildcard-expanded.
- No scripting syntax (`if`, loops, functions) and no running script files.
- `realpath(argv[0])` assumes the shell is started with a path like `./s3`. Started by name from a `PATH` folder, `/proc/self/exe` would be more reliable.
- History numbers restart from 1 for the current list rather than counting up forever like Bash.

---

# Assignment 3: smalloc and sfree

**This submission is part of assignment 3: ELEC50014 Software Systems for Anay Gupta and Qais Masri**

Our own `malloc` and `free` for ELEC50014. Memory comes from the OS with `mmap` and is managed with free lists.

**Core features:**
- best-fit allocation with splitting
- free lists kept in address order, with neighbouring free blocks merged on `sfree`
- three size-class zones (TINY 1 MB, SMALL 3 MB, MEDIUM 6 MB)

**Extensions** (all three from Section 6):
1. a slab allocator for TINY
2. thread safety, using several arenas
3. debugging tools: catching double and invalid frees, write-after-free detection, a leak report and a heap checker

## Building and running

Linux only (we used WSL).

```
SRC="allocator.c freelist.c slab.c"

gcc -Wall -Wextra -pthread -DMEM_SIZE=1024 -I. $SRC tests/test.c -o basic
gcc -Wall -Wextra -pthread -DMEM_SIZE=1024 -DSINGLE_HEAP -DFIRST_FIT -DNO_MERGE -I. $SRC tests/test.c -o basic_v1
gcc -Wall -Wextra -pthread -I. $SRC tests/allocation_stress_test.c -o stress
gcc -Wall -Wextra -pthread -I. $SRC tests/arena_stress_test.c -o stress_zones
gcc -Wall -Wextra -pthread -I. $SRC tests/debug_test.c -o debug_test
gcc -O2 -pthread -I. $SRC tests/thread_test.c -o thread_test
gcc -O2 -pthread -I. $SRC tests/bench.c -o bench
```

| Test | What it does |
|---|---|
| `tests/test.c` | the spec's basic test (1 KB heap) |
| `tests/allocation_stress_test.c` | the spec's stress test, unchanged |
| `tests/arena_stress_test.c` | the same stress test, plus fragmentation for each zone (asked for in Section 5) |
| `tests/debug_test.c` | deliberately bad frees; checks they're caught and the heap survives |
| `tests/thread_test.c` | several threads allocating and freeing at once (`./thread_test 8 500000` runs 8 threads, 500k operations each) |
| `tests/bench.c` | timings, and the memory used by small blocks |

`-DMEM_SIZE=1024` does the same as setting `MEM_SIZE` to 1024 in `allocator.h`, as the spec asks. At 1 KB the TINY zone is too small for a slab page, so TINY uses a normal free list instead.

**Earlier versions.** The flags rebuild each version from the spec out of the same code:

| Version | Flags |
|---|---|
| Version 1 (Section 2) | `-DSINGLE_HEAP -DFIRST_FIT -DNO_MERGE` |
| Version 2, best-fit only | `-DSINGLE_HEAP -DNO_MERGE` |
| Version 2, best-fit and merge | `-DSINGLE_HEAP` |
| Zones (Section 5) | none |

The double-free check and the heap checker rely on the list being in address order, so use them with the default build, not with `-DNO_MERGE`.

**Build flags:**

| Flag | Default | Effect |
|---|---|---|
| `-DMEM_SIZE=n` | 10 MB | total heap size |
| `-DSINGLE_HEAP` | off | one free list over the whole heap instead of three zones (Sections 2–4) |
| `-DFIRST_FIT` | off | first-fit instead of best-fit |
| `-DNO_MERGE` | off | no merging, and freed blocks go on the head of the list instead of in address order (Version 1) |
| `-DNO_SLAB` | off | TINY uses a free list like the other zones |
| `-DPOISON` | off | write-after-free detection (slow, debug only) |
| `-DN_ARENAS=n` | 8 | how many arenas threads are spread over |

## Files

| File | Contents |
|---|---|
| `allocator.c/.h` | `smalloc`, `sfree`, merging, zones, arenas, stats and debug functions |
| `freelist.c/.h` | the block header and all free-list operations |
| `slab.c/.h` | the slab allocator used for TINY |

`allocator.c` decides what to do, while `freelist.c` and `slab.c` handle the data structures. The allocator never walks a list itself.

## Design

**Header.** Every block in a free-list zone starts with a 16-byte header:

```c
typedef struct __common_header_t {
    int size;
    struct __common_header_t *next;
} common_header_t;
```

- `size` is the usable bytes after the header.
- `next` links free blocks together, and is `NULL` while the block is allocated.
- On 64-bit the header is 16 bytes because of padding. The spare bytes are left unused, as the spec says.

**smalloc** picks a zone by size (header included), takes the best-fit block and splits it if there's room. If that zone is full it tries the next bigger one, and returns `NULL` only once MEDIUM has failed too.

**sfree** finds the zone from the address, inserts the block in address order and merges it with both neighbours. Because the list is sorted, a block's neighbours in memory are also its neighbours in the list, so merging is cheap.

**Where we differ from the spec:**
- The spec's struct says `struct common_header *next`, which isn't a type that exists. We point it at the struct's own name.
- The spec draws the header as 8 bytes. On 64-bit it's 16, because of padding. We always use `sizeof`.
- The free-list functions take the list head as a parameter, so one set of functions serves every zone.
- Each zone is `mmap`'d the first time it's used. The spec says "when its free list is empty", but a full zone also has an empty list. Mapping again at that point would lose track of the old memory, and the heap would grow past `MEM_SIZE`.
- If the remainder after a split would be too small to hold a header, the whole block is handed out, so its size can be a few bytes more than `byte_count`.
- Requests over `MEM_SIZE` are refused straight away.

## Results

The stress test seeds its random sizes from the clock, so we give ranges over three runs. Timings were taken on an 8-thread laptop under WSL.

### Fit and merge (Sections 3 and 4)

Built with `-DSINGLE_HEAP` and the other flags above, running the unchanged `allocation_stress_test.c`:

| | Case 1: first-fit, no merge | Case 2: best-fit, no merge | Case 3: best-fit, merge |
|---|---|---|---|
| Flags | `-DSINGLE_HEAP -DFIRST_FIT -DNO_MERGE` | `-DSINGLE_HEAP -DNO_MERGE` | `-DSINGLE_HEAP` |
| Successful requests | 21.2–21.6% | 74.5–77.0% | **100%** |
| Requests before first failure | 817–947 | 2408–3327 | no failure |
| BTF | 1.3–1.4 × | 3.7–4.9 × | - |
| Free list length (final) | ~7500 | ~2600–3000 | ~85 |
| Fragmentation, 1 − L/F (final) | 0.9996 | 0.996 | 0.23–0.46 |

- Without merging, about a quarter of the memory was still free at the first failure, but it was split into thousands of small pieces and none of them could fit a ~30 KB request.
- Best-fit lasts 3–4× longer than first-fit, because it saves the big blocks for big requests.
- With merging, freed blocks join back up with their neighbours and the list stays under about 100 blocks. First-fit also reached 100% once merging was on.

Where a freed block goes in the list matters more than we expected. When we first added `-DNO_MERGE` it still inserted in address order, and first-fit with no merging succeeded on about 50% of requests instead of 21%. Address order makes first-fit use the low end of the heap first, which leaves big blocks free at the top. Inserting at the head, as in Version 1, puts the most recently freed (often small) blocks first, so first-fit keeps splitting them.

Our best-fit, no-merge numbers are better than the spec's Figure 6 (22.6% success, BTF 2.31), though the pattern is the same. Most likely it comes down to details the spec leaves open, such as when to split a block.

**Case 4 (the tipping point).** We raised `LIVE`, the number of blocks held at once. This is the one place we edited a copy of the stress test rather than the original:

```
sed 's/^#define LIVE .*/#define LIVE 600/' tests/allocation_stress_test.c > live_test.c
gcc -pthread -DSINGLE_HEAP -I. $SRC live_test.c -o case4
```

- up to 560: no failures
- 600: the first failures appear, at 95–96% utilisation
- 640 and above: it fails early, at 100% utilisation

The average request is 16 KB, so 580–600 live blocks is about 9.1–9.4 MB of the 10 MB heap. So at this point the heap has actually run out of space, and fragmentation isn't the cause.

### Size-class zones (Section 5)

Three zones (default build, three runs) compared with the single heap:

| | Single heap | Three zones |
|---|---|---|
| (i) Successful requests | 100% | 74.5–75.4% |
| (ii) Requests to first failure | no failure | 406–438 |
| (ii) Bytes allocated to first failure | - | 6.36–6.39 MB |
| (iii) Free memory at first failure | - | 3.61–3.64 MB |
| (iii) Request size at first failure | - | 12–30 KB |
| (iii) Utilisation at first failure | - | 0.64 |
| (iv) BTF | - | 0.64 × |
| (v) Free list length, final / max | ~85 | 370–383 / 378–384 |
| Fragmentation, overall (final) | 0.29–0.46 | 0.37–0.38 |
| Fragmentation, overall (max) | | 0.575 |

Fragmentation for each zone at the end of a run: TINY 0.996, SMALL 0.03–0.04, MEDIUM 0.87–0.94. The free list length for the zones counts each slab page with free slots as one block. That's 252 of the ~375. With `-DNO_SLAB` the length is 116–126, and the other numbers are the same. TINY's fragmentation figure doesn't mean much for a slab (see Extension 1).

The zones do worse here mainly because of the test's request mix:
- Sizes are uniform up to 32 KB, so 75% of requests (94% of the bytes) are over 8 KB, and all of them go to MEDIUM's 6 MB.
- TINY and SMALL stay mostly empty, and requests only ever move up a zone, so that 3.5 MB is never used.
- The overall fragmentation figure hides this, because L is the big empty block in SMALL, which MEDIUM requests can't use.
- Zones pay off when their sizes match the workload. Real programs make far more small allocations than this test does.

## Extension 1: slab allocator for TINY

TINY is split into 4 KB pages, and each page holds equal-sized slots of 16, 32, 64, 128 or 256 bytes.
- Each slot size keeps a list of pages that still have room, and each page keeps a list of its free slots. `smalloc` just takes the first free slot: no search, no split, no header.
- `sfree` finds the page with `(ptr - start) / 4096`, and the slot size from the page.
- A page that becomes completely empty goes back to a shared pool, but one empty page is kept for each slot size. That stops a single small block being allocated and freed over and over from resetting a page each time.
- A bitmap per page records which slots are in use, so double frees are caught.

From `bench.c` (2 million operations, 256 blocks live):

| | Slab | Free list (`-DNO_SLAB`) |
|---|---|---|
| Small requests (1–240 B) | **42–46 ns** | 223–231 ns |
| Mixed requests (1 B–32 KB) | 410–416 ns | 395–407 ns |
| TINY memory per byte requested | 1.37 | 1.13 |

- Small allocations are about 5× faster.
- On memory, rounding up to the next slot size wastes more than a header does. A 17-byte request, for example, takes a 32-byte slot. More slot sizes would cut this down, which is what jemalloc does.
- The stress test results don't change, because fewer than 1% of its requests are small enough for TINY.
- The stress test reports TINY's fragmentation as about 0.996 with the slab on. That's because L is at most one 4 KB page. It doesn't mean anything for a slab, since any free slot can serve any request of its size.

## Extension 2: thread safety with several arenas

There are `N_ARENAS` (default 8) arenas. Each one is a full set of the three zones with its own mutex.
- A thread is given an arena on its first `smalloc`. The choice is stored in a `_Thread_local` variable.
- `sfree` finds the arena from the address, so a block can be freed by a different thread than the one that allocated it.
- A thread only borrows from another arena if its own is full, and only from arenas some thread has already started using. A single-threaded program therefore only ever uses one arena, with the same 10 MB as before.
- Zones are only mapped when first used, so arenas nobody uses cost nothing.

`thread_test.c` fills every block with a pattern based on its address and checks it before freeing, so any overlap between threads' blocks would show up. It also passes blocks between threads, and finishes with a heap check and a leak check. Every run had 0 corrupted blocks, 0 heap problems and 0 leaks.

Millions of operations per second (500k operations per thread):

| Threads | 1 arena | 4 arenas | 8 arenas |
|---|---|---|---|
| 1 | 2.1 | 2.0 | 2.0 |
| 2 | 1.5 | 3.0 | 2.8 |
| 4 | 0.9 | 4.8 | 4.7 |
| 8 | 0.45 | 2.4 | **5.0** |

- With one shared lock, adding threads makes it slower: the threads queue for the lock, and they all share the same lists, which grow longer.
- With one arena per thread it scales to about 2.4× by 4–8 threads, which is why the default is 8 arenas.

## Extension 3: debugging and memory safety

Before this extension, a double free made the program **hang forever**. The sorted insert found the block already in the list and set `a->next = a`.

- Bad frees: a pointer outside every zone, or one that doesn't land exactly on a block header, is an invalid free. One that lands on a free block, or a slab slot whose bit is already clear, is a double free. Either way `sfree` prints a warning and ignores it.
- Write after free (`-DPOISON`): freed memory is filled with `0xDD`, and `smalloc` warns if the pattern has changed when the block is handed out again.
- `allocator_debug_report()` lists the blocks still allocated and counts the bad frees caught.
- `allocator_check_heap()` walks every zone and checks that blocks fill it exactly, lists are sorted with no loops, no two free neighbours are left unmerged, and the slab counts match its bitmaps. The debug, thread and bench tests all call it at the end.

`debug_test.c` tries every kind of bad free, including a double free after a merge. It checks that no block is ever handed out twice, then expects 4 blocks still allocated, 3 double frees and 4 invalid frees. The report matches exactly.

On cost:
- The bad-free checks need no extra memory. Most of their work is the free-list walk that the sorted insert does anyway.
- `-DPOISON` is about 14× slower for mixed sizes, because it writes and then reads every freed byte. That's why it's off by default.

## Limitations

- Reads after free aren't caught. Writes after free are only caught when the block is handed out again.
- Writing past the end of a block isn't caught as it happens. If it reaches the next header, the heap checker will spot it afterwards.
- Memory is never returned to the OS.
- `int size` limits a block to 2 GB.