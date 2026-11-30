#include "s3.h"

///Simple for now, but will be expanded in a following section
void construct_shell_prompt(char shell_prompt[]){
    char cwd[MAX_PROMPT_LEN-6]; // current working directory

    if (getcwd(cwd, MAX_PROMPT_LEN-6) == NULL) {
        /// if folder not found, use default
        strcpy(shell_prompt, "[s3]$");
        return;
    }

    snprintf(shell_prompt, MAX_PROMPT_LEN, "[%s s3]$", cwd);
}

///Prints a shell prompt and reads input from the user
void read_command_line(char line[], char lwd[])
{
    char shell_prompt[MAX_PROMPT_LEN];
    construct_shell_prompt(shell_prompt);
    printf("%s", shell_prompt);

    ///See man page of fgets(...)
    ///syntax of fgets here: https://en.cppreference.com/c/io/fgets
    if (fgets(line, MAX_LINE, stdin) == NULL)
    {
        perror("fgets failed");
        exit(1);
    }   
    ///Remove newline (enter)
    ///replaces [\n with \0 and reduces strlen by 1]
    line[strlen(line) - 1] = '\0';
}

void parse_command(char line[], char *args[], int *argsc)
{
    ///Implements simple tokenization (space delimited)
    ///Note: strtok puts '\0' (null) characters within the existing storage, 
    ///to split it into logical cstrings.
    ///There is no dynamic allocation.

    ///See the man page of strtok(...)
    ///syntax of strtok here: https://www.w3schools.com/c/ref_string_strtok.php
    char *token = strtok(line, " ");
    *argsc = 0;
    
    /// MAX_ARGS - 1 keeps 1 free slot for the NULL
    while (token != NULL && *argsc < MAX_ARGS - 1)
    {
        args[(*argsc)++] = token;
        token = strtok(NULL, " ");
    }
    
    args[*argsc] = NULL; ///args must be null terminated
}

///Launch related functions
void child(char *args[], int argsc){
    execvp(args[ARG_PROGNAME], args);

    ///error if execvp doesnt execute, with exit out of shell
    perror("failed to execute child process");
    exit(1);
}

void launch_program(char *args[], int argsc)
{
    ///Implement this function:

    ///fork() a child process.
    ///In the child part of the code,
    ///call child(args, argv)
    ///For reference, see the code in lecture 2.

    ///Handle the 'exit' command;
    ///so that the shell, not the child process,
    ///exits.

    ///CASE 1: No command entered, empty line
    if(argsc == 0){
        return;
        ///void type used, not int
    }

    ///CASE 2: user initiates exit
    if(!strcmp(args[ARG_PROGNAME], "exit")){
        exit(0);
    }

    ///CASE 3: user performs action
    pid_t rc = fork();

    if(rc < 0){
        perror("forking child failed");
        return;
    }
    else if(rc == 0){
        child(args, argsc);
    }

    /* Extension: DEBUGGING WHETHER CHILD EXITED CORRECTLY:
    FETCH STATUS OF WAIT BEFORE REAPING
    
    else{
        int status;
        waitpid(rc, &status, 0);

        if (WIFEXITED(status)){
            last_exit_status = WEXITSTATUS(status);
        }
        else{
            last_exit_status = -1;
        }
    }
    */

}

int command_with_redirection(char line[]){
    if(strchr(line, '>') || strchr(line, '<')){
        return 1;
    }
    else{
        return 0;
    }
}

int find_redirector_index(char *args[], int argsc){
    for(int i = 0; i < argsc; i++){
        if(strcmp(args[i], "<") == 0 || strcmp(args[i], ">") == 0 || strcmp(args[i], ">>") == 0){
            return i;
        }
    }
    return -1; // no value found
}

void child_with_output_redirected(char *args[], int argsc, char *filename, int is_append){
    int flags = O_WRONLY | O_CREAT;
    if(is_append){
        flags = flags | O_APPEND;
    }
    else{
        flags = flags | O_TRUNC; // > operator
    }
    
    int fd = open(filename, flags, 0644);
    if(fd == -1){
        perror("error opening file");
        exit(1);
    }
    int check = dup2(fd, STDOUT_FILENO); //STDOUT_FILENO is terminal output
    if(check == -1){
        perror("error reading file input");
        exit(1);
    }
    close(fd);
    child(args, argsc);
}

void child_with_input_redirected(char *args[], int argsc, char *filename){
    int flags = O_RDONLY;
    int fd = open(filename, flags);
    if(fd == -1){
        perror("error opening file");
        exit(1);
    }
    int check = dup2(fd, STDIN_FILENO); // STDIN is keyboard / peripheral input
    if(check == -1){
        perror("error reading file input");
        exit(1);
    }
    close(fd);
    child(args, argsc);
}

void launch_program_with_redirection(char *args[], int argsc){
    int pos = find_redirector_index(args, argsc);

    ///ERROR1: pos not found
    if(pos == -1){
        perror("syntax error with operator");
        return;
    }

    ///ERROR2: Filename not found
    if(pos + 1 >= argsc){
        perror("no filename supplied");
        return;
    }

    char *operator = args[pos];
    char *filename = args[pos + 1];

    int op_out = !strcmp(args[pos], ">>");

    args[pos] = NULL;
    argsc = pos;

    pid_t rc = fork();

    if (rc < 0) {
        perror("error forking child");
        return;
    }

    else if (rc == 0) {
        if (strcmp(operator, "<") == 0)
            child_with_input_redirected(args, argsc, filename);
        else
            child_with_output_redirected(args, argsc, filename, op_out);
    }
}

int is_cd(char line[]){
    ///line starts with either "cd *" or is just "cd"
    if(strncmp(line, "cd", 2) == 0 && (line[2] == ' ' || line[2] == '\0')){
        return 1;
   }
   else return 0;
}

void init_lwd(char lwd[]){
    if(getcwd(lwd, MAX_PROMPT_LEN-6) == NULL){
        perror("error fetching directory");
    }
}

void run_cd(char *args[], int argsc, char lwd[]){

    /// separate cases of cd input
    char *dest;

    ///CASE 1: cd
    if(argsc == 1){
        dest = getenv("HOME");
        if(dest == NULL){
            perror("Home cannot be found");
            return;
        }
    }

    ///CASE 2: cd aaa bbb (error)
    else if(argsc > 2){
        perror("too many arguments for cd");
        return;
    }
    else{
        ///CASE 3: cd -
        if(strcmp(args[1], "-") == 0){
            dest = lwd;
        }
        ///CASE 4: cd aaa
        else{
            dest = args[1];
        }
    }

    char cwd[MAX_PROMPT_LEN-6];
    if (getcwd(cwd, MAX_PROMPT_LEN-6) == NULL) {
        perror("current directory not found");
        return;
    }

    if (chdir(dest) == -1) {
        perror("requested directory not found");
        return;
    }

    strcpy(lwd, cwd);
}

int command_with_pipes(char line[]){
    char *check = strchr(line, '|');
    if(check == NULL) return 0;
    else return 1;
}

int split_pipe(char line[], char *commands[]){
    return(split(line, '|', commands));
    /* Earlier version from split without subshell
    int cmdsc = 0;
    char *token = strtok(line, "|");
    
    while (token != NULL && cmdsc < MAX_CMDS - 1)
    {
        commands[cmdsc++] = token;
        token = strtok(NULL, "|");
    }
    
    commands[cmdsc] = NULL; ///array must be null terminated
    return cmdsc;
    */
}

void connect_pipes(int read_in, int *next_pipe){
    ///STEP 1: first command in pipe, use STDIN (default)
    ///else read pipe input from read_in (which is fd[0] of prev arg)
    if (read_in != -1) {
        if (dup2(read_in, STDIN_FILENO) == -1){
            perror("error executing dup2 for read end of pipe"); 
            exit(1);
        }
        close(read_in);
    }

    ///STEP 2: if last command in pipe, use STDOUT default
    ///else write to next arg in pipe i.e. read end of next pipe
    if (next_pipe != NULL) {                   
        if (dup2(next_pipe[1], STDOUT_FILENO) == -1){
            perror("error executing dup2 for write end of pipe");
            exit(1);
        }
        close(next_pipe[0]);
        close(next_pipe[1]);
    }
}

void launch_program_with_pipes(char *commands[], int cmdsc){
    int read_in = -1;
    int fd[2];
    int argsc;
    char *args[MAX_ARGS];
    int end = 0; ///check if last command in pipeline
    for(int i = 0; i < cmdsc; i++){
        int sub = is_subshell(commands[i]);
        if(!sub){
            parse_command(commands[i], args, &argsc);
            if(argsc == 0){
                perror("empty command in pipeline");
                break;
            }
        }
        if(i == cmdsc - 1){ ///Last cmd in array is NULL
            end = 1;
        }

        if(!end && (pipe(fd) == -1)){
            perror("error creating pipe");
            break;
        }

        pid_t rc = fork();
        if(rc < 0){
            perror("error forking child in pipeline");
            break;
        }
        else if(rc == 0){
            if(end){
                connect_pipes(read_in, NULL);
            }
            else{
                connect_pipes(read_in, fd);
            }

            if (sub) {
                char *subshell_line = open_subshell(commands[i]);
                char *sub_args[] = {shell_path, subshell_line, NULL};
                execvp(shell_path, sub_args);
                perror("error starting subshell");
                exit(1);
            }

            ///CHILD PROCESS cannot directly use launch functions
            ///to prevent forking again and wasting memory
            ///NOTE: if both redirection and pipe present,
            ///Redirection overrides pipelining

            int pos = find_redirector_index(args, argsc);
            if (pos == -1) {
                child(args, argsc);                         // plain command
            }
            else {
                if (pos + 1 >= argsc) {
                    perror("no filename supplied");
                    exit(1);                                // we're in the child: exit, not return
                }
                char *op = args[pos];
                char *filename = args[pos + 1];
                args[pos] = NULL;
                int op_out = !strcmp(op, ">>");

                if (strcmp(op, "<") == 0)
                    child_with_input_redirected(args, pos, filename);
                else
                    child_with_output_redirected(args, pos, filename, op_out);
            }
        }
        
        if(read_in != -1){
            close(read_in); ///free up file descriptor slot
            ///if is important because there is no slot at -1
        }

        ///update read_in and free up fd space as parent doesn't write
        if(!end){
            close(fd[1]);
            read_in = fd[0];
        }
    }

    if(read_in != -1){
        close(read_in); ///if child process is killed by user action
    }

    for(int i = 0; i < cmdsc; i++){
        reap();
    }
}

//Redundant function, batching used even if not batched
int is_batched_commands(char line[]){
    char *check = strchr(line, ';');
    if(check == NULL) return 0;
    else return 1;
}

int split_batches(char line[], char *commands[]){
    return split(line, ';', commands);
    /* Earlier version, now replaced with split from subshells
    int cmdsc = 0;
    char *token = strtok(line, ";");
    
    while (token != NULL && cmdsc < MAX_CMDS - 1)
    {
        commands[cmdsc++] = token;
        token = strtok(NULL, ";");
    }
    
    commands[cmdsc] = NULL; ///array must be null terminated
    return cmdsc;
    */
}

///Runs one full command line
///A line with no ';' is simply a batch of one command.
void run_line(char line[], char lwd[]){
    char *commands[MAX_CMDS];
    int cmdsc = split_batches(line, commands);
    if (cmdsc == -1){
        return;
    }
    launch_program_batched(commands, cmdsc, lwd);
}

int is_subshell(char piece[]){
    ///some commands may also use '(' so cannot use strchr
    while(*piece == ' '){
        piece++;
    }
    if(piece[0] != '('){
        return 0;
    }
    else{
        return 1;
    }
}

int split(char line[], char separator, char *pieces[]){
    int bracket = 0;
    int piecesc = 0;
    pieces[piecesc++] = line;
    for(int i = 0; line[i] != '\0'; i++){
        if(line[i] == '('){
            bracket++;
        }
        else if(line[i] == ')'){
            bracket--;
        }
        else if(line[i] == separator && bracket == 0){
            line[i] = '\0';
            if(piecesc < MAX_CMDS - 1){
                pieces[piecesc++] = &line[i+1];
            }
        }
    }

    if (bracket != 0) {
        perror("brackets not closed");
        return -1;
    }

    pieces[piecesc] = NULL;
    return piecesc;
}

char *open_subshell(char piece[]){
    int bracket = 1;
    while(*piece == ' '){
        piece++;
    }
    piece++; ///OMIT '('

    for (int i = 0; piece[i] != '\0'; i++) {
        if(piece[i] == '('){
            bracket++;
        }
        if (piece[i] == ')') {
            bracket--;
            if(bracket == 0){
                piece[i] = '\0';
                break;
            }
        }
    }

    return piece;
}

void launch_program_subshell(char piece[]){
    if(!is_subshell(piece)){
        return;
    }
    pid_t rc = fork();
    if(rc < 0){
        perror("error forking subshell");
        return;
    }
    else if(rc == 0){
        char *subshell_line = open_subshell(piece);
        char *sub_args[] = {shell_path, subshell_line, NULL};
        execvp(shell_path, sub_args);
        perror("error starting subshell");
        exit(1);
    }
    reap(); 
}

void launch_program_batched(char *commands[], int cmdsc, char lwd[]){
    int argsc;
    char *args[MAX_ARGS];
    for(int i = 0; i < cmdsc; i++){
        ///splitting produces " cd" instead of "cd"
        ///this failed is_cd
        ///using the while loop skips the space
        while (*commands[i] == ' '){
            commands[i]++;
        }
        if(is_cd(commands[i])){
            parse_command(commands[i], args, &argsc);
            run_cd(args, argsc, lwd);
        }
        else if (command_with_pipes(commands[i])){
            char *pipe_commands[MAX_CMDS];
            int pipesc = split_pipe(commands[i], pipe_commands);
            launch_program_with_pipes(pipe_commands, pipesc);
        }
        else if (is_subshell(commands[i])) {                 // (a ; b) on its own
            launch_program_subshell(commands[i]);
        }
        else {
            if(command_with_redirection(commands[i])){
                parse_command(commands[i], args, &argsc);
                launch_program_with_redirection(args, argsc);
                reap();
            }
            else{
                parse_command(commands[i], args, &argsc);
                launch_program(args, argsc);
                reap();
            }
        }
    }
}
