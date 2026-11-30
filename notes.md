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