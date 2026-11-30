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

///Constants for array sizes, defined for clarity and code readability
#define MAX_LINE 1024
#define MAX_ARGS 128
#define MAX_PROMPT_LEN 256
#define MAX_CMDS 32

///Enum for readable argument indices (use where required)
enum ArgIndex
{
    ARG_PROGNAME,
    ARG_1,
    ARG_2,
    ARG_3,
};

///With inline functions, the compiler replaces the function call 
///with the actual function code;
///inline improves speed and readability; meant for short functions (a few lines).
///the static here avoids linker errors from multiple definitions (needed with inline).
static inline void reap()
{
    wait(NULL);
}

extern char *shell_path;

///Shell I/O and related functions (add more as appropriate)
void read_command_line(char line[], char lwd[]);
void construct_shell_prompt(char shell_prompt[]);
void parse_command(char line[], char *args[], int *argsc);

///Child functions (add more as appropriate)
void child(char *args[], int argsc);

///Program launching functions (add more as appropriate)
void launch_program(char *args[], int argsc);

///extra main commands for redirection
///the int returns 0 if there is no redirection 1 otherwise
int  command_with_redirection(char line[]);
void launch_program_with_redirection(char *args[], int argsc);

///separating input and output redirection
int find_redirector_index(char *args[], int argsc);
void child_with_output_redirected(char *args[], int argsc, char *filename, int is_append);
void child_with_input_redirected(char *args[], int argsc, char *filename);

///cd functions
void init_lwd(char lwd[]);
int  is_cd(char line[]);
void run_cd(char *args[], int argsc, char lwd[]);

///pipe functions
int command_with_pipes(char line[]);
int split_pipe(char line[], char *commands[]);
void connect_pipes(int read_in, int *next_pipe);
void launch_program_with_pipes(char *commands[], int cmdsc);

///batched commands functions
int is_batched_commands(char line[]);
int split_batches(char line[], char *commands[]);
void launch_program_batched(char *commands[], int cmdsc, char lwd[]);

///subshell functions
int is_subshell(char piece[]);
int split(char line[], char separator, char *pieces[]);
char *open_subshell(char piece[]);

///top-level functions for shell / subshell implementation
void run_line(char line[], char lwd[]);
void launch_program_subshell(char piece[]);
#endif