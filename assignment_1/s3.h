#ifndef _S3_H_
#define _S3_H_

///See reference for what these libraries provide
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <limits.h>     ///PATH_MAX, NAME_MAX
#include <errno.h>      ///errno, EINTR, ECHILD
#include <signal.h>     ///signal(), kill(), SIGINT, SIGTSTP...
#include <termios.h>    ///raw terminal mode for the line editor
#include <glob.h>       ///glob() for * ? [ ] wildcards
#include <dirent.h>     ///opendir()/readdir() for tab completion
#include <ctype.h>      ///isdigit(), isalpha()...
#include <time.h>       ///time for the \t prompt escape
#include <pwd.h>        ///getpwuid() for the user name

///Constants for array sizes, defined for clarity and code readability
#define MAX_LINE 1024
#define MAX_ARGS 256
#define MAX_PROMPT_LEN 1024
#define MAX_DIR_LEN (MAX_PROMPT_LEN - 6)    ///size used for lwd / getcwd buffers
#define MAX_CMDS 32
#define MAX_WORDS_STORE (MAX_LINE * 8)      ///room for words after $VAR and glob expansion
#define MAX_HISTORY 500
#define MAX_JOBS 32
#define MAX_COMPLETIONS 256

///Enum for readable argument indices (use where required)
enum ArgIndex
{
    ARG_PROGNAME,
    ARG_1,
    ARG_2,
    ARG_3,
};

///Readable indices for the two ends of a pipe
enum PipeEnd
{
    FD_READ,
    FD_WRITE
};

///How two commands in an && / || list are joined
enum Joiner
{
    JOIN_AND,
    JOIN_OR
};

///With inline functions, the compiler replaces the function call
///with the actual function code;
///inline improves speed and readability; meant for short functions (a few lines).
///the static here avoids linker errors from multiple definitions (needed with inline).
///(No longer used: wait(NULL) would also collect background jobs, so waiting
/// now goes through wait_for_job(), which knows which job each child belongs to.)
static inline void reap()
{
    wait(NULL);
}

///One parsed command: its words, plus any redirections that were found.
///The words are copied into 'store' (quotes removed, $VARs and wildcards
///expanded), and args[] points into it.
typedef struct
{
    char *args[MAX_ARGS];
    int   argsc;
    char  store[MAX_WORDS_STORE];
    int   store_used;
    char *in_file;      ///  < file
    char *out_file;     ///  > file  or  >> file
    int   append;       ///  1 for >>
    char *err_file;     ///  2> file
    int   err_to_out;   ///  2>&1
} Command;

///A job: everything started from one command line piece
///(a single command, a pipeline, or a subshell), for fg / bg / jobs.
typedef struct
{
    int   id;                 ///job number shown to the user (0 = free slot)
    pid_t pgid;               ///process group (interactive shell only)
    pid_t pids[MAX_CMDS];     ///one per process; set to 0 once it has finished
    int   npids;
    int   alive;              ///processes that have not finished yet
    int   stopped;            ///1 after Ctrl+Z (or SIGTTIN etc.)
    int   reported;           ///1 once a "Stopped" message has been printed
    int   last_status;        ///raw wait() status of the last process in the pipeline
    char  text[MAX_LINE];     ///the command as typed, for messages
} Job;

///Path used to re-run this shell for subshells (set in main from argv[0])
extern char *shell_path;
///Exit status of the last command ($?)
extern int last_status;

///Start-up and shutdown
void init_shell(int argc);
void exit_shell(int code);

///Shell I/O and related functions
void read_command_line(char line[], char lwd[]);
void construct_shell_prompt(char shell_prompt[]);
int  read_line_interactive(const char prompt[], char buf[], int size);

///Parsing
int  parse_command(const char line[], Command *cmd);
int  split(char line[], char separator, char *pieces[], int background[]);
int  split_pipe(char line[], char *commands[]);
int  split_batches(char line[], char *commands[], int background[]);
int  split_and_or(char line[], char *parts[], int joiners[]);
int  is_subshell(char piece[]);
char *open_subshell(char piece[], char **rest);

///Running commands
void run_line(char line[], char lwd[]);
void launch_program_batched(char *commands[], int cmdsc, int background[], char lwd[]);
void run_and_or(char piece[], int background, char lwd[]);
void run_command(char piece[], int background, char lwd[]);
void launch_program_with_pipes(char *commands[], int cmdsc, int background, const char text[], char lwd[]);
void connect_pipes(int read_in, int *next_pipe);
int  apply_redirections(Command *cmd);
void child(char *args[], int argsc);
void exec_subshell(char piece[]);

///Built-in commands
int  is_builtin(const char name[]);
int  run_builtin(Command *cmd, char lwd[]);
void init_lwd(char lwd[]);
int  run_cd(char *args[], int argsc, char lwd[]);

///History
int  expand_history(char line[]);
void add_history(const char line[]);

///Job control
void check_background_jobs(void);

#endif
