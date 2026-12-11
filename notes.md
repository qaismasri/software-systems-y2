A .h file is a header file. It's a list of things your other files need to know about, without the actual code. Think of it as a table of contents, or the menu from earlier: it says what exists, and the .c files say how it works.

s3main.c takes a Command Line input, separates each word / command into an array of args (parse), and executes each arg individually.

s3.h has a header file that defines which functions and standard libraries will be used.
Every function declared in s3.h is like a promise, and the declared function must be defined in s3.c (keeping that promise).

Use perror vs printf to print errors since perror prints level 2 descriptors (printf prints level 1 descriptors)
if printf is used, if output is written to external fstreams like out.txt, error messages written to that file instead of terminal.

Build shell with gcc -Wall *.c -o s3
./s3

TASK2:

If input output fstreams are involved using different files, redirection is required.

Need to cut args before <, > or >> operators as commands do not understand these operators (eg. ls)

fd	name	used for
0	stdin	input (the keyboard)
1	stdout	normal output (the screen)
2	stderr	error messages

open or dup2 executed from child process to prevent parent pointing at out.txt

Flags include O_WRONLY, O_CREAT, O_RDONLY, O_APPEND included in s3.h

open() takes 0644 for output redirected as permission to create a new file.

TASK 3: cd implementation

getcwd returns path of current working directory
lwd is last working directory

could think abt make it nicer with space, max prompt len - 7 then

TASK 4:

output of first cmd is input of second cmd with pipes

use connect pipes to define input output and put them in child functions

break used instead of return in a 'for' loop in a function
return used in function
exit used in parent of shell main

fd creates an array of integers with fd[0] = read address, fd[1] = write address
fd stores pointers to file descriptor tables:
0: STDIN
1: STDOUT
2: STDERR
3 onwards: free slots for other input/output (could be files)

TASK 5: Batching

using a semicolon to separate commands, then run each command individually

Task 6: subshell

1. identify where pointer is for brackets '(' and ')'
2. split into subshells
3. fork shell to subshells
4. handle input / output of subshells with batching and piping

splitting into subshells involves identifying brackets, but either a pipe or batch can succeed the subshell. hence, a splitting function must be used that can either use '|' or ';' as the separator.

if inside brackets, dont split; else, split

if subshell executed, argc > 1

Where do argc and argv come from?

You never call main yourself, and nothing in your code passes it argc and argv. They come from whoever exec'd your program, through the kernel.

Think about what your shell does to run ls -l:

c
char *args[] = {"ls", "-l", NULL};
execvp("ls", args);

That array has to reach ls somehow. During exec, the kernel loads the new program and copies that argument array onto the new process's stack. (Lecture 3: exec "reinitializes the stack so that it includes the command-line arguments of the new program".) Then a small piece of startup code from the C library runs first, counts the arguments, and calls:

c
main(argc, argv);     // argc = 2,  argv = {"ls", "-l", NULL}

So ls's main receives exactly the array your shell built. argv is that array, and argc is how many entries it has (not counting the NULL).

Your own shell is no different. When you type ./s3 in Bash, Bash does the same thing: fork, then execvp("./s3", {"./s3", NULL}). So your main starts with:

argc = 1
argv = {"./s3", NULL}
What happens for a subshell

Your shell is now on the other side of that: it's the one building the array and calling exec.

your shell (parent)                    child                          new s3 process
──────────────────                     ─────                          ──────────────
sees "(cd /tmp ; ls)"
fork ─────────────────────────────▶    sub_args = {"./s3",
                                                   "cd /tmp ; ls",
                                                   NULL}
                                       execvp("./s3", sub_args)
                                       ──── kernel copies sub_args onto the new stack ───▶
                                                                      main(argc = 2,
                                                                           argv = {"./s3", "cd /tmp ; ls", NULL})
                                                                      argc > 1 → subshell mode
                                                                      run_line("cd /tmp ; ls")
                                                                      return 0 → process ends
reap() ◀──────────────────────────────────────────────────────────────────────┘

That's why main checks argc:

argc == 1: started by a person typing ./s3, so show a prompt and loop
argc == 2: started by your own shell as a subshell, so run argv[1] and finish
Does argv[0] mean anything special?

By convention, argv[0] is the program's own name, written the way it was started. That's why your exec arrays always repeat the program name in slot 0 ({"ls", "-l", NULL}): ls expects its own name there. Programs mostly use it in error messages (ls: cannot access ...).

We use it for a second purpose: finding our own program so we can run it again. If you started the shell with ./s3, then argv[0] is "./s3", and exec'ing that starts another copy.

It's only a convention, though, and there are two catches:

It's whatever the caller wrote. Someone could exec your program with any name in slot 0. Bash always puts what you typed, so in practice it's fine.
It may be a relative path. "./s3" means "s3 in the current folder". If a subshell does cd /tmp and then starts another subshell (nesting, Task 7), ./s3 would be looked up in /tmp and not found. That's why I suggested turning it into an absolute path once at startup, with realpath() or /proc/self/exe.

trying to cd into var/log/ gives error as access is denied into kernel (system-level)...

Task 7 : Nested shell

Uses anagram comparison method by +1, -1 to cmp 0

error in nested subshell is in changing cds,A .h file is a header file. It's a list of things your other files need to know about, without the actual code. Think of it as a table of contents, or the menu from earlier: it says what exists, and the .c files say how it works.

s3main.c takes a Command Line input, separates each word / command into an array of args (parse), and executes each arg individually.

s3.h has a header file that defines which functions and standard libraries will be used.
Every function declared in s3.h is like a promise, and the declared function must be defined in s3.c (keeping that promise).

Use perror vs printf to print errors since perror prints level 2 descriptors (printf prints level 1 descriptors)
if printf is used, if output is written to external fstreams like out.txt, error messages written to that file instead of terminal.

Build shell with gcc -Wall *.c -o s3
./s3

TASK2:

If input output fstreams are involved using different files, redirection is required.

Need to cut args before <, > or >> operators as commands do not understand these operators (eg. ls)

fd	name	used for
0	stdin	input (the keyboard)
1	stdout	normal output (the screen)
2	stderr	error messages

open or dup2 executed from child process to prevent parent pointing at out.txt

Flags include O_WRONLY, O_CREAT, O_RDONLY, O_APPEND included in s3.h

open() takes 0644 for output redirected as permission to create a new file.

TASK 3: cd implementation

getcwd returns path of current working directory
lwd is last working directory

could think abt make it nicer with space, max prompt len - 7 then

TASK 4:

output of first cmd is input of second cmd with pipes

use connect pipes to define input output and put them in child functions

break used instead of return in a 'for' loop in a function
return used in function
exit used in parent of shell main

fd creates an array of integers with fd[0] = read address, fd[1] = write address
fd stores pointers to file descriptor tables:
0: STDIN
1: STDOUT
2: STDERR
3 onwards: free slots for other input/output (could be files)

TASK 5: Batching

using a semicolon to separate commands, then run each command individually

Task 6: subshell

1. identify where pointer is for brackets '(' and ')'
2. split into subshells
3. fork shell to subshells
4. handle input / output of subshells with batching and piping

splitting into subshells involves identifying brackets, but either a pipe or batch can succeed the subshell. hence, a splitting function must be used that can either use '|' or ';' as the separator.

if inside brackets, dont split; else, split

if subshell executed, argc > 1

Where do argc and argv come from?

You never call main yourself, and nothing in your code passes it argc and argv. They come from whoever exec'd your program, through the kernel.

Think about what your shell does to run ls -l:

c
char *args[] = {"ls", "-l", NULL};
execvp("ls", args);

That array has to reach ls somehow. During exec, the kernel loads the new program and copies that argument array onto the new process's stack. (Lecture 3: exec "reinitializes the stack so that it includes the command-line arguments of the new program".) Then a small piece of startup code from the C library runs first, counts the arguments, and calls:

c
main(argc, argv);     // argc = 2,  argv = {"ls", "-l", NULL}

So ls's main receives exactly the array your shell built. argv is that array, and argc is how many entries it has (not counting the NULL).

Your own shell is no different. When you type ./s3 in Bash, Bash does the same thing: fork, then execvp("./s3", {"./s3", NULL}). So your main starts with:

argc = 1
argv = {"./s3", NULL}
What happens for a subshell

Your shell is now on the other side of that: it's the one building the array and calling exec.

your shell (parent)                    child                          new s3 process
──────────────────                     ─────                          ──────────────
sees "(cd /tmp ; ls)"
fork ─────────────────────────────▶    sub_args = {"./s3",
                                                   "cd /tmp ; ls",
                                                   NULL}
                                       execvp("./s3", sub_args)
                                       ──── kernel copies sub_args onto the new stack ───▶
                                                                      main(argc = 2,
                                                                           argv = {"./s3", "cd /tmp ; ls", NULL})
                                                                      argc > 1 → subshell mode
                                                                      run_line("cd /tmp ; ls")
                                                                      return 0 → process ends
reap() ◀──────────────────────────────────────────────────────────────────────┘

That's why main checks argc:

argc == 1: started by a person typing ./s3, so show a prompt and loop
argc == 2: started by your own shell as a subshell, so run argv[1] and finish
Does argv[0] mean anything special?

By convention, argv[0] is the program's own name, written the way it was started. That's why your exec arrays always repeat the program name in slot 0 ({"ls", "-l", NULL}): ls expects its own name there. Programs mostly use it in error messages (ls: cannot access ...).

We use it for a second purpose: finding our own program so we can run it again. If you started the shell with ./s3, then argv[0] is "./s3", and exec'ing that starts another copy.

It's only a convention, though, and there are two catches:

It's whatever the caller wrote. Someone could exec your program with any name in slot 0. Bash always puts what you typed, so in practice it's fine.
It may be a relative path. "./s3" means "s3 in the current folder". If a subshell does cd /tmp and then starts another subshell (nesting, Task 7), ./s3 would be looked up in /tmp and not found. That's why I suggested turning it into an absolute path once at startup, with realpath() or /proc/self/exe.

trying to cd into var/log/ gives error as access is denied into kernel (system-level)...

Task 7: nested subshells

each subshell is a full copy of s3, so nesting kind of just works by itself - every level only deals with its own outer brackets

open_subshell has to find the MATCHING ')' not the first one -> depth counter, +1 on '(' and -1 on ')', cut when it hits 0
this counter is basically the "stack" the brief talks about. only one kind of bracket so we only ever need the height of the stack, an int does it

"./s3" breaks after a cd inside a subshell (looks for /tmp/s3...) -> realpath(argv[0]) once at the very start of main, before anything can cd

realpath needs a PATH_MAX sized buffer, it doesnt know how big ours is

unmatched brackets: if depth isnt 0 at the end of split -> error, dont run anything. also stop early if depth goes below 0 (a ')' before its '(')


things i got wrong earlier (keeping them here so i remember)

- not "executes each arg individually" - it runs ONE program (args[0]) and gives it the rest as its arguments
- perror writes to fd 2 (stderr), not "level 2"
- fd[0] / fd[1] arent addresses, theyre just the locker numbers in the fd table
- /var/log permission denied isnt the kernel, its normal file permissions (root owns the folder). the kernel just enforces it
- perror only makes sense right after a syscall fails, otherwise you get random stuff like ": Success" or ": Invalid argument" from an old errno


EXTENSIONS

general
had to stop using reap() / wait(NULL) - it grabs ANY child, including background jobs. switched to waitpid + a job table
everything still builds with plain gcc *.c -o s3 so no readline (would need -lreadline). wrote the line editor ourselves instead
fflush(stdout) before every fork!! the child gets a copy of printf's buffer, so unprinted text can come out twice or in the wrong order. saw this with "sleep 1 & echo hi"


1. quotes "" and ''

strtok cant do quotes, it just cuts at every space. wrote our own tokenizer, goes char by char with an "inside quotes" flag
'...' = everything literal. "..." = still expands $VAR
quotes get removed from the word: a"b c"d -> ab cd (one word)
split() also has to skip over quoted bits, otherwise echo "a;b" gets split into two commands. same for | and ( inside quotes
parse_command doesnt cut the line in place anymore, it copies words into a store[] inside the Command struct. needed because $VAR can make a word longer than it was


2. redirection (< and > together, 2>, 2>&1)

the tokenizer spots < > >> 2> while reading, saves the filename, and leaves them out of args
so ls doesnt see them, same idea as cutting args in task 2 but now handles more than one

used a struct (Command) to keep args + in_file + out_file + err_file together - first time using structs

no spaces needed anymore: sort<in>out works because < and > end a word

2>&1 = make fd 2 point wherever fd 1 points -> just dup2(1, 2) after the stdout redirect

(cmd 2>&1 > f behaves like > f 2>&1 in ours, bash cares about the order)


3. globbing * ? []

glob() from <glob.h> does the actual matching and gives back a list of filenames

only glob words with an UNQUOTED * ? [ -> "*.c" stays as *.c
trick: quoted wildcard chars get a backslash in front before calling glob so theyre matched literally

no matches -> keep the word as typed (bash does this too, echo *.xyz prints *.xyz)

glob mallocs the results, so copy them into our store and globfree straight away


4. $VAR, $?, ~ , export/unset

getenv() to look up, setenv() for export. children inherit the environment automatically through exec

$? = last_status, which we now actually track (exit code of the last command)

~ only expands at the start of a word

$UNSET on its own disappears completely, but "" stays as an empty argument


5. && and ||

every program exits with a code, 0 = success. waitpid gives it to us, WEXITSTATUS() pulls the number out

&& runs the next bit only if last_status == 0, || only if it isnt killed by a signal -> 128 + signal number (ctrl+c = 130), unknown command = 127. same numbers as bash

split order matters: ; and & first, then && ||, then |, then the actual command

subshells return their status now so (exit 3) ; echo $? prints 3


6. history

each line goes into an array (strdup -> malloc'd copy) and gets appended to ~/.s3_history

loaded back in at startup so history survives closing the shell
!! = last command, !n = number n, !-n = n commands ago.

replaced before running, then printed like bash does

dont save blank lines or the exact same command twice in a row


7. line editor + tab completion

normally the terminal holds the whole line until enter (canonical mode). termios raw mode turns that off so we get every key straight away

have to draw the line ourselves then - \r goes back to the start, \033[K clears the rest of the line

arrow keys arent one char, theyre escape sequences: up = ESC [ A, down = ESC [ B, right = C, left = D

raw mode is only on while typing, switched back off before running anything (otherwise programs like cat get weird input)
also turned off ISIG in raw mode so ctrl+c at the prompt comes in as a normal char (3) and just clears the line

tab: first word -> look for commands in every PATH folder (opendir/readdir + access X_OK) plus builtins. otherwise -> files in the folder

one match = fill it in, several = fill in as far as they all agree, nothing new to add = list them

names with spaces get a backslash added so they stay one word
only used when stdin is a real terminal (isatty), so piping a script into s3 still works the old way with fgets


8. custom prompt

[user@host ~/dir s3]$ with colours. colours are just escape codes like \033[1;32m (green)
home folder shown as ~ like bash
shows the exit code in red when the last command failed
prompt '...' builtin to make your own, escapes like bash's PS1: \u \h \w \W \t \?

use single quotes when setting it otherwise the backslashes get eaten by the tokenizer

plain old prompt when output isnt a terminal so test scripts dont fill up with colour codes


9. ctrl+c / ctrl+z (signals)

these keys send signals: ctrl+c = SIGINT, ctrl+z = SIGTSTP
shell ignores them (signal(SIGINT, SIG_IGN)) so it doesnt die
BUT ignored signals stay ignored through exec, so every child has to set them back to SIG_DFL before exec, otherwise you cant ctrl+c anything


10. job control: &, jobs, fg, bg

the hardest one by far xD

each job gets its own process group (setpgid) so a whole pipeline gets paused/killed together, not just one process
only one process group "owns" the terminal at a time (tcsetpgrp) - give it to the job, take it back after
set the group in BOTH parent and child after fork, because we dont know which one runs first (race)

job table remembers pids, whether its running or stopped, and the text to print

waitpid(-1, &status, WUNTRACED) also tells us when something gets STOPPED (ctrl+z), not just when it exits

bg / fg send SIGCONT to the whole group (kill(-pgid, ...) - negative = whole group)

background jobs: dont wait. before each prompt, waitpid with WNOHANG (= check but dont block) and print "Done"

subshells must NOT watch for stops (no WUNTRACED) otherwise they think their command finished when it was only paused
only the top level shell on a terminal does job control. subshells and piped input just run commands

exit with stopped jobs -> warns once, second exit actually leaves (and hangs up the jobs)