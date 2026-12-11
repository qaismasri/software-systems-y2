#include "s3.h"

/* =====================================================================
 *  Global shell state
 * ===================================================================== */

int last_status = 0;                    ///exit status of the last command ($?)

static int   interactive = 0;           ///1 = top-level shell reading from a terminal
static pid_t shell_pid;                 ///our own pid (children must not act as the shell)
static pid_t shell_pgid;                ///our process group, which owns the terminal
static struct termios shell_tmodes;     ///terminal settings to restore after raw input / jobs
static Job   jobs[MAX_JOBS];
static int   warned_stopped = 0;        ///"there are stopped jobs" already shown once

static char *history[MAX_HISTORY];
static int   history_count = 0;
static char  history_file[PATH_MAX] = "";

static char  prompt_format[MAX_PROMPT_LEN] = "";   ///set with the 'prompt' built-in

static const char *builtin_names[] = {
    "cd", "exit", "history", "jobs", "fg", "bg", "export", "unset", "prompt", NULL
};

static void load_history(void);


/* =====================================================================
 *  Start-up and shutdown
 * ===================================================================== */

///Sets up the shell. Job control, the line editor and the history file are
///only used by the top-level shell on a terminal: a subshell, or a shell whose
///input comes from a pipe or a file, just runs commands.
void init_shell(int argc){
    shell_pid = getpid();
    interactive = (argc == 1 && isatty(STDIN_FILENO));
    if (!interactive){
        return;
    }

    ///Wait until we are in the foreground before taking over the terminal
    while (tcgetpgrp(STDIN_FILENO) != (shell_pgid = getpgrp())){
        kill(-shell_pgid, SIGTTIN);
    }

    ///The shell itself ignores the keyboard signals; its children get them back
    signal(SIGINT, SIG_IGN);    ///Ctrl+C
    signal(SIGQUIT, SIG_IGN);   ///Ctrl+backslash
    signal(SIGTSTP, SIG_IGN);   ///Ctrl+Z
    signal(SIGTTIN, SIG_IGN);   ///background read from the terminal
    signal(SIGTTOU, SIG_IGN);   ///background write to the terminal settings

    ///Put the shell in its own process group and give it the terminal
    shell_pgid = getpid();
    if (setpgid(shell_pgid, shell_pgid) == -1 && errno != EPERM){
        perror("s3: setpgid");
    }
    tcsetpgrp(STDIN_FILENO, shell_pgid);
    tcgetattr(STDIN_FILENO, &shell_tmodes);

    load_history();
}

///Sends a signal to every process of a job
static void signal_job(Job *job, int sig){
    if (interactive && job->pgid > 0){
        kill(-job->pgid, sig);              ///negative pid = the whole process group
        return;
    }
    for (int i = 0; i < job->npids; i++){
        if (job->pids[i] > 0){
            kill(job->pids[i], sig);
        }
    }
}

///Leaves the shell. The top-level shell hangs up its jobs first, like Bash.
void exit_shell(int code){
    if (interactive && getpid() == shell_pid){
        for (int j = 0; j < MAX_JOBS; j++){
            if (jobs[j].id != 0){
                signal_job(&jobs[j], SIGHUP);
                signal_job(&jobs[j], SIGCONT);  ///stopped jobs must run to receive SIGHUP
            }
        }
    }
    exit(code & 0xff);
}


/* =====================================================================
 *  Prompt
 * ===================================================================== */

///Appends text to the prompt without going past the end of the buffer
static void prompt_append(char prompt[], size_t *len, const char text[]){
    size_t n = strlen(text);
    if (*len + n >= MAX_PROMPT_LEN){
        n = MAX_PROMPT_LEN - 1 - *len;
    }
    memcpy(prompt + *len, text, n);
    *len += n;
    prompt[*len] = '\0';
}

///The current directory, with the home directory shown as ~
static void display_dir(char out[], size_t size){
    char cwd[MAX_DIR_LEN];
    if (getcwd(cwd, sizeof(cwd)) == NULL){
        snprintf(out, size, "?");
        return;
    }
    char *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    if (hl > 0 && strncmp(cwd, home, hl) == 0 && (cwd[hl] == '/' || cwd[hl] == '\0')){
        snprintf(out, size, "~%s", cwd + hl);
    }
    else{
        snprintf(out, size, "%s", cwd);
    }
}

///Builds a prompt from a format string. Escapes (similar to Bash's PS1):
///  \u user    \h host    \w directory (with ~)    \W last part of the directory
///  \t time    \! history number    \? last exit status, only if it was non-zero
///  \e escape character (for colours)    \n new line    \$ dollar    \\ backslash
static void expand_prompt(const char format[], char prompt[]){
    size_t len = 0;
    char piece[MAX_DIR_LEN];
    prompt[0] = '\0';

    for (const char *f = format; *f != '\0'; f++){
        if (*f != '\\' || f[1] == '\0'){
            char one[2] = { *f, '\0' };
            prompt_append(prompt, &len, one);
            continue;
        }
        f++;
        piece[0] = '\0';
        switch (*f){
            case 'u': {
                struct passwd *pw = getpwuid(getuid());
                const char *user = getenv("USER");
                snprintf(piece, sizeof(piece), "%s", user ? user : (pw ? pw->pw_name : "?"));
                break;
            }
            case 'h': {
                gethostname(piece, sizeof(piece) - 1);
                piece[sizeof(piece) - 1] = '\0';
                char *dot = strchr(piece, '.');
                if (dot) *dot = '\0';
                break;
            }
            case 'w': display_dir(piece, sizeof(piece)); break;
            case 'W': {
                char dir[MAX_DIR_LEN];
                display_dir(dir, sizeof(dir));
                char *slash = strrchr(dir, '/');
                snprintf(piece, sizeof(piece), "%s", (slash && slash[1]) ? slash + 1 : dir);
                break;
            }
            case 't': {
                time_t now = time(NULL);
                strftime(piece, sizeof(piece), "%H:%M:%S", localtime(&now));
                break;
            }
            case '!': snprintf(piece, sizeof(piece), "%d", history_count + 1); break;
            case '?': if (last_status != 0) snprintf(piece, sizeof(piece), " %d", last_status); break;
            case 'e': snprintf(piece, sizeof(piece), "\033"); break;
            case 'n': snprintf(piece, sizeof(piece), "\n"); break;
            case '$': snprintf(piece, sizeof(piece), "$"); break;
            case '\\': snprintf(piece, sizeof(piece), "\\"); break;
            default:  snprintf(piece, sizeof(piece), "\\%c", *f); break;
        }
        prompt_append(prompt, &len, piece);
    }
}

///Builds the prompt: a custom one if the user set it with 'prompt', a coloured
///default on a terminal, or the original plain prompt when output isn't a terminal.
void construct_shell_prompt(char shell_prompt[]){
    if (prompt_format[0] != '\0'){
        expand_prompt(prompt_format, shell_prompt);
    }
    else if (isatty(STDOUT_FILENO)){
        expand_prompt("[\\e[1;32m\\u@\\h\\e[0m \\e[1;34m\\w\\e[0m s3\\e[1;31m\\?\\e[0m]$ ", shell_prompt);
    }
    else{
        char cwd[MAX_DIR_LEN];
        if (getcwd(cwd, sizeof(cwd)) == NULL){
            strcpy(shell_prompt, "[s3]$");
        }
        else{
            snprintf(shell_prompt, MAX_PROMPT_LEN, "[%s s3]$", cwd);
        }
    }
}

///Prints a shell prompt and reads input from the user
void read_command_line(char line[], char lwd[]){
    (void)lwd;   ///kept for the starter code's signature
    char shell_prompt[MAX_PROMPT_LEN];
    construct_shell_prompt(shell_prompt);

    if (interactive){
        if (read_line_interactive(shell_prompt, line, MAX_LINE) == -1){   ///Ctrl+D on an empty line
            printf("exit\n");
            exit_shell(last_status);
        }
        return;
    }

    printf("%s", shell_prompt);
    fflush(stdout);
    if (fgets(line, MAX_LINE, stdin) == NULL){     ///end of input: leave like 'exit'
        exit_shell(last_status);
    }
    size_t len = strlen(line);
    if (len > 0 && line[len - 1] == '\n'){         ///remove the newline (Enter)
        line[len - 1] = '\0';
    }
}


/* =====================================================================
 *  Line editor: arrow keys, history browsing, tab completion
 * ===================================================================== */

///Raw mode: we get every key press straight away, and nothing is echoed,
///so the shell can handle arrows, Tab, Ctrl+C etc. itself.
static void enable_raw_mode(void){
    struct termios raw = shell_tmodes;
    raw.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_iflag &= ~(IXON | ICRNL);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSADRAIN, &raw);
}

static void disable_raw_mode(void){
    tcsetattr(STDIN_FILENO, TCSADRAIN, &shell_tmodes);
}

///Redraws the prompt and the line, then puts the cursor back at 'pos'
static void redraw_line(const char prompt[], const char buf[], int len, int pos){
    printf("\r%s%.*s\033[K", prompt, len, buf);   ///\033[K clears the rest of the screen line
    if (len > pos){
        printf("\033[%dD", len - pos);              ///move the cursor left
    }
    fflush(stdout);
}

static int  completion_count;
static char completions[MAX_COMPLETIONS][NAME_MAX + 2];
static int  completion_is_dir[MAX_COMPLETIONS];

static void add_completion(const char name[], int is_dir){
    if (completion_count >= MAX_COMPLETIONS){
        return;
    }
    for (int i = 0; i < completion_count; i++){
        if (strcmp(completions[i], name) == 0){
            return;                                  ///already listed (e.g. in two PATH folders)
        }
    }
    snprintf(completions[completion_count], sizeof(completions[0]), "%s", name);
    completion_is_dir[completion_count++] = is_dir;
}

///Candidates for a command name: built-ins, then programs in every PATH folder
static void gather_commands(const char prefix[]){
    size_t pl = strlen(prefix);
    for (int i = 0; builtin_names[i] != NULL; i++){
        if (strncmp(builtin_names[i], prefix, pl) == 0){
            add_completion(builtin_names[i], 0);
        }
    }
    char *path = getenv("PATH");
    if (path == NULL){
        return;
    }
    char copy[4096];
    snprintf(copy, sizeof(copy), "%s", path);
    for (char *dir = strtok(copy, ":"); dir != NULL; dir = strtok(NULL, ":")){
        DIR *d = opendir(dir);
        if (d == NULL){
            continue;
        }
        struct dirent *entry;
        while ((entry = readdir(d)) != NULL){
            if (entry->d_name[0] == '.' || strncmp(entry->d_name, prefix, pl) != 0){
                continue;
            }
            char full[PATH_MAX + NAME_MAX + 2];
            struct stat st;
            snprintf(full, sizeof(full), "%s/%s", dir, entry->d_name);
            if (access(full, X_OK) == 0 && stat(full, &st) == 0 && S_ISREG(st.st_mode)){
                add_completion(entry->d_name, 0);
            }
        }
        closedir(d);
    }
}

///Candidates for a file name. 'word' may contain a folder part ("src/ma"):
///that part is searched, and only the last part is matched.
static void gather_files(const char word[]){
    const char *slash = strrchr(word, '/');
    const char *prefix = slash ? slash + 1 : word;
    size_t pl = strlen(prefix);

    char dir[PATH_MAX];
    if (slash == NULL){
        strcpy(dir, ".");
    }
    else if (word[0] == '~' && getenv("HOME")){
        snprintf(dir, sizeof(dir), "%s%.*s", getenv("HOME"), (int)(slash - word), word + 1);
    }
    else if (slash == word){
        strcpy(dir, "/");
    }
    else{
        snprintf(dir, sizeof(dir), "%.*s", (int)(slash - word), word);
    }

    DIR *d = opendir(dir);
    if (d == NULL){
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL){
        const char *name = entry->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0){
            continue;
        }
        if (name[0] == '.' && prefix[0] != '.'){
            continue;                                ///hidden files only if asked for
        }
        if (strncmp(name, prefix, pl) != 0){
            continue;
        }
        char full[PATH_MAX + NAME_MAX + 2];
        struct stat st;
        snprintf(full, sizeof(full), "%s/%s", dir, name);
        add_completion(name, stat(full, &st) == 0 && S_ISDIR(st.st_mode));
    }
    closedir(d);
}

///Tab: completes the word under the cursor. One match is filled in fully;
///several matches are filled in as far as they agree, and if that adds
///nothing they are listed. Returns the new cursor position.
static int complete_word(char buf[], int *len, int pos, int size){
    ///find the start of the word the cursor is in
    int start = pos;
    while (start > 0 && strchr(" \t;|&()<>", buf[start - 1]) == NULL){
        start--;
    }
    char word[MAX_LINE];
    snprintf(word, sizeof(word), "%.*s", pos - start, buf + start);

    ///is this the first word of a command? (only spaces before it, back to a separator)
    int k = start - 1;
    while (k >= 0 && buf[k] == ' '){
        k--;
    }
    int command_position = (k < 0 || strchr(";|&(", buf[k]) != NULL);

    completion_count = 0;
    const char *prefix;
    if (command_position && strchr(word, '/') == NULL){
        gather_commands(word);
        prefix = word;
    }
    else{
        gather_files(word);
        const char *slash = strrchr(word, '/');
        prefix = slash ? slash + 1 : word;
    }

    if (completion_count == 0){
        putchar('\a');                               ///nothing matches: beep
        return pos;
    }

    ///how far do all the matches agree?
    size_t pl = strlen(prefix);
    size_t common = strlen(completions[0]);
    for (int i = 1; i < completion_count; i++){
        size_t j = 0;
        while (j < common && completions[i][j] == completions[0][j]){
            j++;
        }
        common = j;
    }

    ///the text to add; spaces and quotes in names get a backslash so the
    ///name stays one word (e.g.  space\ name.txt )
    char insert[2 * NAME_MAX + 3] = "";
    size_t n_ins = 0;
    for (size_t i = pl; i < common; i++){
        char ch = completions[0][i];
        if (strchr(" \t'\"\\", ch) != NULL){
            insert[n_ins++] = '\\';
        }
        insert[n_ins++] = ch;
    }
    insert[n_ins] = '\0';
    if (completion_count == 1){
        strcat(insert, completion_is_dir[0] ? "/" : " ");
    }

    if (insert[0] == '\0'){                          ///nothing more to fill in: list the choices
        printf("\r\n");
        for (int i = 0; i < completion_count; i++){
            printf("%s%s  ", completions[i], completion_is_dir[i] ? "/" : "");
        }
        printf("\r\n");
        return pos;
    }

    int n = (int)strlen(insert);
    if (*len + n >= size){
        return pos;
    }
    memmove(buf + pos + n, buf + pos, *len - pos);
    memcpy(buf + pos, insert, n);
    *len += n;
    return pos + n;
}

///Replaces the line being edited with a history entry (or the saved line)
static void load_into_line(char buf[], int size, const char text[], int *len, int *pos){
    snprintf(buf, size, "%s", text);
    *len = *pos = (int)strlen(buf);
}

///Reads one line from the terminal with editing support:
///  Left/Right, Home/End, Backspace, Delete    move and edit
///  Up/Down                                    browse history
///  Tab                                        complete a command or file name
///  Ctrl+A / Ctrl+E / Ctrl+U                   start / end / clear to start
///  Ctrl+C                                     abandon the line
///  Ctrl+D                                     on an empty line: leave the shell
///Returns the line length, or -1 for Ctrl+D on an empty line.
int read_line_interactive(const char prompt[], char buf[], int size){
    int len = 0, pos = 0;
    int hist_index = history_count;          ///history_count = "the line being typed"
    char saved[MAX_LINE] = "";               ///what was typed before browsing history

    enable_raw_mode();
    redraw_line(prompt, buf, len, pos);

    while (1){
        char c;
        ssize_t r = read(STDIN_FILENO, &c, 1);
        if (r <= 0){
            if (r < 0 && errno == EINTR){
                continue;
            }
            disable_raw_mode();
            return -1;
        }

        if (c == '\r' || c == '\n'){                         ///Enter
            buf[len] = '\0';
            printf("\r\n");
            break;
        }
        else if (c == 4){                                    ///Ctrl+D
            if (len == 0){
                printf("\r\n");
                disable_raw_mode();
                return -1;
            }
            if (pos < len){
                memmove(buf + pos, buf + pos + 1, len - pos - 1);
                len--;
            }
        }
        else if (c == 3){                                    ///Ctrl+C
            printf("^C\r\n");
            len = pos = 0;
            hist_index = history_count;
            last_status = 130;
        }
        else if (c == 127 || c == 8){                        ///Backspace
            if (pos > 0){
                memmove(buf + pos - 1, buf + pos, len - pos);
                pos--;
                len--;
            }
        }
        else if (c == '\t'){
            pos = complete_word(buf, &len, pos, size);
        }
        else if (c == 1){                                    ///Ctrl+A
            pos = 0;
        }
        else if (c == 5){                                    ///Ctrl+E
            pos = len;
        }
        else if (c == 21){                                   ///Ctrl+U
            memmove(buf, buf + pos, len - pos);
            len -= pos;
            pos = 0;
        }
        else if (c == 27){                                   ///escape sequence (arrow keys etc.)
            char seq[3];
            if (read(STDIN_FILENO, &seq[0], 1) != 1 || read(STDIN_FILENO, &seq[1], 1) != 1){
                continue;
            }
            if (seq[0] == '[' && seq[1] >= '0' && seq[1] <= '9'){   ///ESC [ n ~
                if (read(STDIN_FILENO, &seq[2], 1) != 1 || seq[2] != '~'){
                    continue;
                }
                if (seq[1] == '3' && pos < len){                    ///Delete
                    memmove(buf + pos, buf + pos + 1, len - pos - 1);
                    len--;
                }
                else if (seq[1] == '1' || seq[1] == '7'){           ///Home
                    pos = 0;
                }
                else if (seq[1] == '4' || seq[1] == '8'){           ///End
                    pos = len;
                }
            }
            else if (seq[0] == '[' || seq[0] == 'O'){
                switch (seq[1]){
                    case 'A':                                       ///Up: older history
                        if (hist_index > 0){
                            if (hist_index == history_count){
                                snprintf(saved, sizeof(saved), "%.*s", len, buf);
                            }
                            hist_index--;
                            load_into_line(buf, size, history[hist_index], &len, &pos);
                        }
                        break;
                    case 'B':                                       ///Down: newer history
                        if (hist_index < history_count){
                            hist_index++;
                            load_into_line(buf, size,
                                hist_index == history_count ? saved : history[hist_index], &len, &pos);
                        }
                        break;
                    case 'C': if (pos < len) pos++; break;          ///Right
                    case 'D': if (pos > 0) pos--; break;            ///Left
                    case 'H': pos = 0; break;                       ///Home
                    case 'F': pos = len; break;                     ///End
                }
            }
        }
        else if ((unsigned char)c >= 32 && len < size - 1){         ///ordinary character
            memmove(buf + pos + 1, buf + pos, len - pos);
            buf[pos++] = c;
            len++;
        }
        redraw_line(prompt, buf, len, pos);
    }

    disable_raw_mode();
    return len;
}


/* =====================================================================
 *  Parsing a command: quotes, $VARs, ~, wildcards and redirections
 * ===================================================================== */

///Adds one character to the current word. 'pat' builds a second copy of the
///word for glob(): characters that were quoted get a backslash in front of
///* ? [ ] so they are matched literally.
static int emit(Command *cmd, char pat[], size_t *pl, size_t pat_size, char ch, int quoted){
    if (cmd->store_used >= MAX_WORDS_STORE - 1 || *pl + 2 >= pat_size){
        fprintf(stderr, "s3: command too long\n");
        return -1;
    }
    cmd->store[cmd->store_used++] = ch;
    if (quoted && strchr("*?[]\\", ch) != NULL){
        pat[(*pl)++] = '\\';
    }
    pat[(*pl)++] = ch;
    return 0;
}

///Expands $NAME, ${NAME}, $? and $$ starting at *pp (which points at the '$').
///Returns 1 if something was expanded, 0 if this '$' is just a character, -1 on error.
static int expand_variable(const char **pp, Command *cmd, char pat[], size_t *pl, size_t pat_size){
    const char *p = *pp + 1;
    char name[128];
    char number[24];
    size_t n = 0;
    const char *value;

    if (*p == '?'){
        snprintf(number, sizeof(number), "%d", last_status);
        value = number;
        p++;
    }
    else if (*p == '$'){
        snprintf(number, sizeof(number), "%d", (int)getpid());
        value = number;
        p++;
    }
    else if (*p == '{'){
        p++;
        while (*p != '\0' && *p != '}' && n < sizeof(name) - 1){
            name[n++] = *p++;
        }
        if (*p != '}'){
            fprintf(stderr, "s3: bad substitution\n");
            return -1;
        }
        p++;
        name[n] = '\0';
        value = getenv(name);
    }
    else if (isalpha((unsigned char)*p) || *p == '_'){
        while ((isalnum((unsigned char)*p) || *p == '_') && n < sizeof(name) - 1){
            name[n++] = *p++;
        }
        name[n] = '\0';
        value = getenv(name);
    }
    else{
        return 0;
    }

    if (value != NULL){
        for (const char *v = value; *v != '\0'; v++){
            if (emit(cmd, pat, pl, pat_size, *v, 1) == -1){   ///values aren't globbed
                return -1;
            }
        }
    }
    *pp = p;
    return 1;
}

///Reads one word starting at *pp, handling '...' and "..." quotes, backslash
///escapes, $VARs and a leading ~. Stops at an unquoted space, < or >.
///The word is written to cmd->store (finished with '\0'). Sets *has_glob if an
///unquoted * ? or [ was seen, and *had_quotes if any quotes were used.
static int read_word(const char **pp, Command *cmd, char pat[], size_t pat_size,
                     int *has_glob, int *had_quotes){
    const char *p = *pp;
    size_t pl = 0;
    char quote = 0;                 ///the quote we are inside, or 0
    int at_start = 1;
    *has_glob = 0;
    *had_quotes = 0;

    while (*p != '\0'){
        char ch = *p;

        if (quote == 0 && (ch == ' ' || ch == '\t' || ch == '<' || ch == '>')){
            break;
        }
        if (quote == 0 && (ch == '\'' || ch == '"')){        ///opening quote
            quote = ch;
            *had_quotes = 1;
            p++;
            at_start = 0;
            continue;
        }
        if (quote != 0 && ch == quote){                       ///closing quote
            quote = 0;
            p++;
            continue;
        }
        if (ch == '\\' && quote != '\'' && p[1] != '\0'){     ///backslash escape
            if (quote == '"' && strchr("\"\\$", p[1]) == NULL){
                if (emit(cmd, pat, &pl, pat_size, '\\', 1) == -1) return -1;
            }
            else{
                p++;
            }
            if (emit(cmd, pat, &pl, pat_size, *p, 1) == -1) return -1;
            p++;
            at_start = 0;
            continue;
        }
        if (ch == '$' && quote != '\''){                      ///$VAR (not inside '...')
            int r = expand_variable(&p, cmd, pat, &pl, pat_size);
            if (r == -1) return -1;
            if (r == 1){
                at_start = 0;
                continue;
            }
        }
        if (ch == '~' && at_start && quote == 0 && getenv("HOME") != NULL &&
            (p[1] == '/' || p[1] == '\0' || p[1] == ' ' || p[1] == '\t')){
            for (const char *h = getenv("HOME"); *h != '\0'; h++){
                if (emit(cmd, pat, &pl, pat_size, *h, 1) == -1) return -1;
            }
            p++;
            at_start = 0;
            continue;
        }

        if (quote == 0 && (ch == '*' || ch == '?' || ch == '[')){
            *has_glob = 1;
        }
        if (emit(cmd, pat, &pl, pat_size, ch, quote != 0) == -1) return -1;
        p++;
        at_start = 0;
    }

    if (quote != 0){
        fprintf(stderr, "s3: unmatched %c\n", quote);
        return -1;
    }
    cmd->store[cmd->store_used++] = '\0';
    pat[pl] = '\0';
    *pp = p;
    return 0;
}

///Adds the word that starts at store[start] to args
static int add_arg(Command *cmd, int start){
    if (cmd->argsc >= MAX_ARGS - 1){
        fprintf(stderr, "s3: too many arguments\n");
        return -1;
    }
    cmd->args[cmd->argsc++] = &cmd->store[start];
    return 0;
}

///Expands a wildcard word. Matching names replace the word; if nothing
///matches, the word is kept as typed (like Bash).
static int add_glob_matches(Command *cmd, const char pattern[], int start){
    glob_t g;
    if (glob(pattern, 0, NULL, &g) != 0){
        globfree(&g);
        return add_arg(cmd, start);
    }
    cmd->store_used = start;            ///drop the literal word, use the matches instead
    for (size_t i = 0; i < g.gl_pathc; i++){
        size_t len = strlen(g.gl_pathv[i]) + 1;
        if (cmd->store_used + (int)len > MAX_WORDS_STORE || cmd->argsc >= MAX_ARGS - 1){
            fprintf(stderr, "s3: too many matches for %s\n", pattern);
            globfree(&g);
            return -1;
        }
        memcpy(&cmd->store[cmd->store_used], g.gl_pathv[i], len);
        cmd->args[cmd->argsc++] = &cmd->store[cmd->store_used];
        cmd->store_used += (int)len;
    }
    globfree(&g);
    return 0;
}

///Reads a redirection starting at *pp:  < file   > file   >> file   2> file   2>&1
static int parse_redirection(const char **pp, Command *cmd){
    const char *p = *pp;
    char **target;

    if (p[0] == '2' && p[1] == '>'){
        p += 2;
        if (p[0] == '&' && p[1] == '1'){
            cmd->err_to_out = 1;
            *pp = p + 2;
            return 0;
        }
        target = &cmd->err_file;
    }
    else if (p[0] == '>'){
        p++;
        cmd->append = 0;
        if (*p == '>'){
            cmd->append = 1;
            p++;
        }
        target = &cmd->out_file;
    }
    else{
        p++;
        target = &cmd->in_file;
    }

    while (*p == ' ' || *p == '\t'){
        p++;
    }
    if (*p == '\0' || *p == '<' || *p == '>'){
        fprintf(stderr, "s3: syntax error: missing file name after redirection\n");
        return -1;
    }

    char pat[MAX_LINE * 2];
    int has_glob, had_quotes;
    int start = cmd->store_used;
    if (read_word(&p, cmd, pat, sizeof(pat), &has_glob, &had_quotes) == -1){
        return -1;
    }
    *target = &cmd->store[start];
    *pp = p;
    return 0;
}

///Splits one command into words and redirections.
///Unlike strtok, this understands quotes ("a b" is one word), $VARs, ~,
///wildcards, and redirections with or without spaces (ls>out, sort<in).
///Any number of redirections can be given, in any position.
int parse_command(const char line[], Command *cmd){
    cmd->argsc = 0;
    cmd->store_used = 0;
    cmd->in_file = cmd->out_file = cmd->err_file = NULL;
    cmd->append = 0;
    cmd->err_to_out = 0;

    const char *p = line;
    while (1){
        while (*p == ' ' || *p == '\t'){
            p++;
        }
        if (*p == '\0'){
            break;
        }
        if (*p == '<' || *p == '>' || (p[0] == '2' && p[1] == '>')){
            if (parse_redirection(&p, cmd) == -1){
                return -1;
            }
            continue;
        }

        char pat[MAX_LINE * 2];
        int has_glob, had_quotes;
        int start = cmd->store_used;
        if (read_word(&p, cmd, pat, sizeof(pat), &has_glob, &had_quotes) == -1){
            return -1;
        }
        if (cmd->store[start] == '\0' && !had_quotes){
            cmd->store_used = start;         ///$UNSET expanded to nothing: no word at all
        }
        else if (has_glob){
            if (add_glob_matches(cmd, pat, start) == -1) return -1;
        }
        else if (add_arg(cmd, start) == -1){
            return -1;
        }
    }
    cmd->args[cmd->argsc] = NULL;            ///args must be NULL terminated
    return 0;
}


/* =====================================================================
 *  Splitting a line: ;  &  &&  ||  |   (outside brackets and quotes)
 * ===================================================================== */

///Moves past a quoted section starting at line[i]; returns the index of the
///closing quote (or of the final '\0' if it never closes).
static int skip_quoted(const char line[], int i){
    char quote = line[i];
    for (i++; line[i] != '\0'; i++){
        if (quote == '"' && line[i] == '\\' && line[i + 1] != '\0'){
            i++;
        }
        else if (line[i] == quote){
            return i;
        }
    }
    return i;
}

///Is line[i] the separator we are splitting on?
static int is_separator(const char line[], int i, char separator){
    char ch = line[i];
    char prev = (i > 0) ? line[i - 1] : '\0';
    char next = line[i + 1];
    if (separator == '|'){
        return ch == '|' && next != '|' && prev != '|';           ///not part of ||
    }
    if (separator == ';'){
        if (ch == ';') return 1;
        return ch == '&' && next != '&' && prev != '&'            ///not part of &&
                         && prev != '>' && next != '>';           ///not 2>&1 or &>
    }
    return 0;
}

///Splits a line on a separator, but only outside brackets and quotes, so
///"(a ; b) ; c" gives two pieces and echo "a;b" stays whole.
///For ';' a lone '&' also ends a piece and marks it as a background job
///(background[k] = 1); pass NULL when that isn't needed.
///Returns the number of pieces, or -1 if brackets or quotes don't match.
int split(char line[], char separator, char *pieces[], int background[]){
    int depth = 0;
    int count = 0;
    pieces[count] = line;
    if (background) background[count] = 0;
    count++;

    for (int i = 0; line[i] != '\0'; i++){
        char ch = line[i];
        if (ch == '\'' || ch == '"'){
            i = skip_quoted(line, i);
            if (line[i] == '\0'){
                fprintf(stderr, "s3: unmatched %c\n", ch);
                return -1;
            }
        }
        else if (ch == '\\' && line[i + 1] != '\0'){
            i++;
        }
        else if (ch == '('){
            depth++;
        }
        else if (ch == ')'){
            depth--;
            if (depth < 0){                 ///')' with no matching '('
                break;
            }
        }
        else if (depth == 0 && is_separator(line, i, separator)){
            if (background) background[count - 1] = (ch == '&');
            line[i] = '\0';
            if (count < MAX_CMDS - 1){
                pieces[count] = &line[i + 1];
                if (background) background[count] = 0;
                count++;
            }
        }
    }

    if (depth != 0){
        fprintf(stderr, "s3: unmatched brackets\n");
        return -1;
    }
    pieces[count] = NULL;
    return count;
}

int split_pipe(char line[], char *commands[]){
    return split(line, '|', commands, NULL);
}

int split_batches(char line[], char *commands[], int background[]){
    return split(line, ';', commands, background);
}

///Splits a piece on && and || (outside brackets and quotes).
///joiners[k] says how part k+1 is joined to part k.
int split_and_or(char line[], char *parts[], int joiners[]){
    int depth = 0;
    int count = 1;
    parts[0] = line;

    for (int i = 0; line[i] != '\0'; i++){
        char ch = line[i];
        if (ch == '\'' || ch == '"'){
            i = skip_quoted(line, i);
            if (line[i] == '\0') break;
        }
        else if (ch == '\\' && line[i + 1] != '\0'){
            i++;
        }
        else if (ch == '('){
            depth++;
        }
        else if (ch == ')'){
            depth--;
        }
        else if (depth == 0 && (ch == '&' || ch == '|') && line[i + 1] == ch && count < MAX_CMDS){
            joiners[count - 1] = (ch == '&') ? JOIN_AND : JOIN_OR;
            line[i] = '\0';
            parts[count++] = &line[i + 2];
            i++;
        }
    }

    ///"&& ls" or "ls ||" has an empty side
    for (int k = 0; k < count && count > 1; k++){
        const char *s = parts[k];
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '\0'){
            fprintf(stderr, "s3: syntax error near && or ||\n");
            return -1;
        }
    }
    return count;
}

int is_subshell(char piece[]){
    ///some commands may also use '(' so cannot use strchr
    while (*piece == ' ' || *piece == '\t'){
        piece++;
    }
    return piece[0] == '(';
}

///Strips the outer brackets from a subshell piece, in place, using a depth
///counter so nested brackets stay intact:  "(a ; (b ; c)) > f" -> "a ; (b ; c)".
///*rest is set to whatever followed the matching ')' (e.g. a redirection).
char *open_subshell(char piece[], char **rest){
    while (*piece == ' ' || *piece == '\t'){
        piece++;
    }
    piece++;                                ///step over the opening '('

    int depth = 1;
    for (int i = 0; piece[i] != '\0'; i++){
        if (piece[i] == '\'' || piece[i] == '"'){
            i = skip_quoted(piece, i);
            if (piece[i] == '\0') break;
        }
        else if (piece[i] == '('){
            depth++;
        }
        else if (piece[i] == ')'){
            depth--;
            if (depth == 0){                ///this ')' matches the opening '('
                piece[i] = '\0';
                *rest = &piece[i + 1];
                return piece;
            }
        }
    }
    *rest = piece + strlen(piece);
    return piece;
}


/* =====================================================================
 *  Running a line:  ;  &  →  && ||  →  |  →  one command
 * ===================================================================== */

///Runs one full command line. A line with no ';' is simply a batch of one.
void run_line(char line[], char lwd[]){
    char *commands[MAX_CMDS];
    int background[MAX_CMDS];
    int cmdsc = split_batches(line, commands, background);
    if (cmdsc == -1){
        last_status = 2;
        return;
    }
    launch_program_batched(commands, cmdsc, background, lwd);
}

///Runs each piece of a batch in turn, regardless of success or failure
void launch_program_batched(char *commands[], int cmdsc, int background[], char lwd[]){
    for (int i = 0; i < cmdsc; i++){
        run_and_or(commands[i], background[i], lwd);
    }
}

///Runs  a && b || c : each part runs only if the previous result allows it
void run_and_or(char piece[], int background, char lwd[]){
    char text[MAX_LINE];
    snprintf(text, sizeof(text), "%s", piece);     ///copy before splitting changes it
    for (int i = (int)strlen(text) - 1; i >= 0 && (text[i] == ' ' || text[i] == '\t'); i--){
        text[i] = '\0';
    }

    char *parts[MAX_CMDS];
    int joiners[MAX_CMDS];
    int n = split_and_or(piece, parts, joiners);
    if (n == -1){
        last_status = 2;
        return;
    }

    ///"a && b &" runs the whole list in the background, as a subshell
    if (n > 1 && background){
        char wrapped[MAX_LINE + 2];
        snprintf(wrapped, sizeof(wrapped), "(%s)", text);
        char *stages[] = { wrapped, NULL };
        launch_program_with_pipes(stages, 1, 1, text, lwd);
        return;
    }

    run_command(parts[0], background, lwd);
    for (int i = 1; i < n; i++){
        int run = (joiners[i - 1] == JOIN_AND) ? (last_status == 0) : (last_status != 0);
        if (run){
            run_command(parts[i], 0, lwd);
        }
    }
}

///Runs a command with its redirections applied in the shell itself, then
///puts stdin/stdout/stderr back (for built-ins like  history > file).
static int run_builtin_in_shell(Command *cmd, char lwd[]){
    int saved[3] = { -1, -1, -1 };
    int redirected = (cmd->in_file || cmd->out_file || cmd->err_file || cmd->err_to_out);

    if (redirected){
        for (int fd = 0; fd < 3; fd++){
            saved[fd] = dup(fd);
        }
    }
    int status = 1;
    if (!redirected || apply_redirections(cmd) == 0){
        status = run_builtin(cmd, lwd);
    }
    fflush(stdout);
    fflush(stderr);
    for (int fd = 0; fd < 3; fd++){
        if (saved[fd] != -1){
            dup2(saved[fd], fd);
            close(saved[fd]);
        }
    }
    return status;
}

///Runs one piece: a single command, a pipeline, or a subshell
void run_command(char piece[], int background, char lwd[]){
    while (*piece == ' ' || *piece == '\t'){
        piece++;
    }
    if (*piece == '\0'){
        return;
    }

    char text[MAX_LINE];                             ///the command as typed, for job messages
    snprintf(text, sizeof(text), "%s", piece);
    for (int i = (int)strlen(text) - 1; i >= 0 && (text[i] == ' ' || text[i] == '\t'); i--){
        text[i] = '\0';
    }

    char *stages[MAX_CMDS];
    int nstages = split_pipe(piece, stages);
    if (nstages == -1){
        last_status = 2;
        return;
    }

    ///A built-in on its own (cd, exit, fg...) must run in the shell itself
    if (nstages == 1 && !is_subshell(stages[0])){
        Command cmd;
        if (parse_command(stages[0], &cmd) == -1){
            last_status = 2;
            return;
        }
        if (cmd.argsc == 0){
            return;
        }
        if (!background && is_builtin(cmd.args[ARG_PROGNAME])){
            last_status = run_builtin_in_shell(&cmd, lwd);
            return;
        }
    }
    launch_program_with_pipes(stages, nstages, background, text, lwd);
}


/* =====================================================================
 *  Launching processes
 * ===================================================================== */

void connect_pipes(int read_in, int *next_pipe){
    ///STEP 1: if not the first command, read from the previous pipe
    if (read_in != -1){
        if (dup2(read_in, STDIN_FILENO) == -1){
            perror("s3: dup2 (pipe read end)");
            exit(1);
        }
        close(read_in);
    }
    ///STEP 2: if not the last command, write into the next pipe
    if (next_pipe != NULL){
        if (dup2(next_pipe[FD_WRITE], STDOUT_FILENO) == -1){
            perror("s3: dup2 (pipe write end)");
            exit(1);
        }
        close(next_pipe[FD_READ]);
        close(next_pipe[FD_WRITE]);
    }
}

///Opens a file and makes 'target' (0, 1 or 2) point to it
static int redirect_fd(const char file[], int flags, int target){
    int fd = open(file, flags, 0644);
    if (fd == -1){
        fprintf(stderr, "s3: %s: %s\n", file, strerror(errno));
        return -1;
    }
    if (dup2(fd, target) == -1){
        perror("s3: dup2");
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

///Applies all of a command's redirections. Returns -1 if a file can't be opened.
int apply_redirections(Command *cmd){
    if (cmd->in_file && redirect_fd(cmd->in_file, O_RDONLY, STDIN_FILENO) == -1){
        return -1;
    }
    if (cmd->out_file &&
        redirect_fd(cmd->out_file, O_WRONLY | O_CREAT | (cmd->append ? O_APPEND : O_TRUNC), STDOUT_FILENO) == -1){
        return -1;
    }
    if (cmd->err_file && redirect_fd(cmd->err_file, O_WRONLY | O_CREAT | O_TRUNC, STDERR_FILENO) == -1){
        return -1;
    }
    if (cmd->err_to_out && dup2(STDOUT_FILENO, STDERR_FILENO) == -1){
        perror("s3: dup2");
        return -1;
    }
    return 0;
}

void child(char *args[], int argsc){
    (void)argsc;
    execvp(args[ARG_PROGNAME], args);
    ///only reached if execvp failed
    fprintf(stderr, "s3: %s: %s\n", args[ARG_PROGNAME], strerror(errno));
    exit(127);
}

///Runs in a child: applies any redirection written after the ')' and then
///replaces this process with a fresh copy of the shell, passing the text
///inside the brackets as argv[1]. Never returns.
void exec_subshell(char piece[]){
    char *rest;
    char *inside = open_subshell(piece, &rest);

    Command redir;
    if (parse_command(rest, &redir) == -1){
        exit(2);
    }
    if (redir.argsc > 0){
        fprintf(stderr, "s3: syntax error near '%s'\n", redir.args[ARG_PROGNAME]);
        exit(2);
    }
    if (apply_redirections(&redir) == -1){
        exit(1);
    }

    char *sub_args[] = { shell_path, inside, NULL };
    execvp(shell_path, sub_args);
    perror("s3: error starting subshell");
    exit(1);
}

///In a newly forked child: join the job's process group (so Ctrl+C / Ctrl+Z
///reach the whole job and not the shell) and restore the default signals.
static void setup_child(pid_t pgid, int foreground){
    if (interactive){
        pid_t pid = getpid();
        if (pgid == 0){
            pgid = pid;                    ///first process: it leads the group
        }
        setpgid(pid, pgid);
        if (foreground){
            tcsetpgrp(STDIN_FILENO, pgid);
        }
    }
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGTSTP, SIG_DFL);
    signal(SIGTTIN, SIG_DFL);
    signal(SIGTTOU, SIG_DFL);
}

static Job *add_job(pid_t pgid, pid_t pids[], int npids, const char text[]);
static void foreground_job(Job *job, int resume);

///Starts a job: one process per stage, connected by pipes. A single command
///is just a pipeline of one. Each stage may be a subshell, and may have
///redirections (a file overrides the pipe if both are given).
void launch_program_with_pipes(char *commands[], int cmdsc, int background, const char text[], char lwd[]){
    int read_in = -1;
    int fd[2];
    pid_t pgid = 0;
    pid_t pids[MAX_CMDS];
    int started = 0;
    Command cmd;

    for (int i = 0; i < cmdsc; i++){
        int end = (i == cmdsc - 1);
        int sub = is_subshell(commands[i]);

        if (!sub){
            if (parse_command(commands[i], &cmd) == -1){
                last_status = 2;
                break;
            }
            if (cmd.argsc == 0){
                fprintf(stderr, "s3: empty command in pipeline\n");
                last_status = 2;
                break;
            }
        }
        if (!end && pipe(fd) == -1){
            perror("s3: pipe");
            break;
        }

        fflush(stdout);                            ///don't let the child inherit unprinted output
        pid_t rc = fork();
        if (rc < 0){
            perror("s3: fork");
            if (!end){
                close(fd[FD_READ]);
                close(fd[FD_WRITE]);
            }
            break;
        }
        if (rc == 0){
            ///CHILD: pipes first, then any redirection (so a file wins), then run
            setup_child(pgid, !background);
            connect_pipes(read_in, end ? NULL : fd);
            if (sub){
                exec_subshell(commands[i]);
            }
            if (apply_redirections(&cmd) == -1){
                exit(1);
            }
            if (is_builtin(cmd.args[ARG_PROGNAME])){   ///e.g.  history | grep ls
                exit(run_builtin(&cmd, lwd));
            }
            child(cmd.args, cmd.argsc);
        }

        ///PARENT
        if (interactive){
            if (pgid == 0){
                pgid = rc;
            }
            setpgid(rc, pgid);                     ///also set here, so there's no race
        }
        pids[started++] = rc;
        if (read_in != -1){
            close(read_in);                        ///the child has its own copy
        }
        if (!end){
            close(fd[FD_WRITE]);                   ///the parent never writes into the pipe
            read_in = fd[FD_READ];                 ///the next command reads from here
        }
    }
    if (read_in != -1){
        close(read_in);                            ///only if we stopped early
    }
    if (started == 0){
        return;
    }

    Job *job = add_job(pgid, pids, started, text);
    if (job == NULL){                              ///job table full: just wait for them
        fprintf(stderr, "s3: too many jobs\n");
        for (int i = 0; i < started; i++){
            waitpid(pids[i], NULL, 0);
        }
        return;
    }
    if (background){
        printf("[%d] %d\n", job->id, pgid ? pgid : pids[0]);
        fflush(stdout);
        last_status = 0;
    }
    else{
        foreground_job(job, 0);
    }
}


/* =====================================================================
 *  Job control
 * ===================================================================== */

///Lowest job number not in use
static int next_job_id(void){
    for (int id = 1; ; id++){
        int used = 0;
        for (int j = 0; j < MAX_JOBS; j++){
            if (jobs[j].id == id){
                used = 1;
            }
        }
        if (!used){
            return id;
        }
    }
}

static Job *add_job(pid_t pgid, pid_t pids[], int npids, const char text[]){
    for (int j = 0; j < MAX_JOBS; j++){
        if (jobs[j].id != 0){
            continue;
        }
        Job *job = &jobs[j];
        job->id = next_job_id();
        job->pgid = pgid;
        job->npids = npids;
        job->alive = npids;
        job->stopped = 0;
        job->reported = 0;
        job->last_status = 0;
        for (int i = 0; i < npids; i++){
            job->pids[i] = pids[i];
        }
        snprintf(job->text, sizeof(job->text), "%s", text);
        return job;
    }
    return NULL;
}

static void remove_job(Job *job){
    job->id = 0;
}

///Records what waitpid() told us about one process
static void update_job_status(pid_t pid, int status){
    for (int j = 0; j < MAX_JOBS; j++){
        Job *job = &jobs[j];
        if (job->id == 0){
            continue;
        }
        for (int k = 0; k < job->npids; k++){
            if (job->pids[k] != pid){
                continue;
            }
            if (WIFSTOPPED(status)){
                job->stopped = 1;
            }
            else{                                   ///exited, or killed by a signal
                if (k == job->npids - 1){
                    job->last_status = status;      ///a pipeline's status is its last command's
                }
                job->pids[k] = 0;
                job->alive--;
            }
            return;
        }
    }
}

///Turns a wait() status into a shell exit code: the program's exit code,
///or 128 + the signal number if it was killed (130 for Ctrl+C)
static int status_to_code(int status){
    if (WIFEXITED(status)){
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)){
        return 128 + WTERMSIG(status);
    }
    return 0;
}

///Waits until every process in the job has finished, or the job is stopped.
///Only the interactive shell watches for stops (WUNTRACED): a subshell that
///did would think its command had finished when the job was paused.
static void wait_for_job(Job *job){
    int flags = interactive ? WUNTRACED : 0;
    while (job->alive > 0 && !job->stopped){
        int status;
        pid_t pid = waitpid(-1, &status, flags);
        if (pid < 0){
            if (errno == EINTR){
                continue;
            }
            job->alive = 0;                         ///ECHILD: nothing left to wait for
            break;
        }
        update_job_status(pid, status);
    }
}

///Gives the job the terminal, (optionally) continues it, and waits for it
static void foreground_job(Job *job, int resume){
    if (interactive){
        tcsetpgrp(STDIN_FILENO, job->pgid);
    }
    if (resume){
        job->stopped = 0;
        job->reported = 0;
        signal_job(job, SIGCONT);
    }

    wait_for_job(job);

    if (interactive){
        tcsetpgrp(STDIN_FILENO, shell_pgid);        ///take the terminal back
        tcsetattr(STDIN_FILENO, TCSADRAIN, &shell_tmodes);
    }

    if (job->stopped){
        printf("\n[%d]+  Stopped                 %s\n", job->id, job->text);
        job->reported = 1;
        last_status = 128 + SIGTSTP;
        return;
    }
    last_status = status_to_code(job->last_status);
    if (interactive && WIFSIGNALED(job->last_status) && WTERMSIG(job->last_status) == SIGINT){
        printf("\n");
    }
    remove_job(job);
}

///Collects finished/stopped background jobs without waiting, and reports
///them (called before each prompt, like Bash's "[1]+ Done" messages)
void check_background_jobs(void){
    int status;
    pid_t pid;
    int flags = WNOHANG | (interactive ? WUNTRACED : 0);
    while ((pid = waitpid(-1, &status, flags)) > 0){
        update_job_status(pid, status);
    }
    for (int j = 0; j < MAX_JOBS; j++){
        Job *job = &jobs[j];
        if (job->id == 0){
            continue;
        }
        if (job->alive == 0){
            printf("[%d]+  Done                    %s\n", job->id, job->text);
            remove_job(job);
        }
        else if (job->stopped && !job->reported){
            printf("[%d]+  Stopped                 %s\n", job->id, job->text);
            job->reported = 1;
        }
    }
    fflush(stdout);
}

static int has_stopped_jobs(void){
    for (int j = 0; j < MAX_JOBS; j++){
        if (jobs[j].id != 0 && jobs[j].stopped){
            return 1;
        }
    }
    return 0;
}

///Finds the job named by  %n  or  n , or the newest job if none is given
static Job *find_job(Command *cmd){
    if (cmd->argsc < 2){
        Job *newest = NULL;
        for (int j = 0; j < MAX_JOBS; j++){
            if (jobs[j].id != 0 && (newest == NULL || jobs[j].id > newest->id)){
                newest = &jobs[j];
            }
        }
        return newest;
    }
    const char *spec = cmd->args[ARG_1];
    if (spec[0] == '%'){
        spec++;
    }
    int id = atoi(spec);
    for (int j = 0; j < MAX_JOBS; j++){
        if (jobs[j].id != 0 && jobs[j].id == id){
            return &jobs[j];
        }
    }
    return NULL;
}


/* =====================================================================
 *  History
 * ===================================================================== */

///Adds a line to the in-memory list (dropping the oldest when full)
static void remember(const char line[]){
    if (history_count == MAX_HISTORY){
        free(history[0]);
        memmove(history, history + 1, (MAX_HISTORY - 1) * sizeof(char *));
        history_count--;
    }
    history[history_count] = strdup(line);
    if (history[history_count] != NULL){
        history_count++;
    }
}

///Loads ~/.s3_history at start-up
static void load_history(void){
    const char *home = getenv("HOME");
    if (home == NULL){
        return;
    }
    snprintf(history_file, sizeof(history_file), "%s/.s3_history", home);
    FILE *f = fopen(history_file, "r");
    if (f == NULL){
        return;
    }
    char line[MAX_LINE];
    while (fgets(line, sizeof(line), f) != NULL){
        line[strcspn(line, "\n")] = '\0';
        if (line[0] != '\0'){
            remember(line);
        }
    }
    fclose(f);
}

///Records a command line (not blank lines or an exact repeat of the last one),
///and appends it to the history file in an interactive shell
void add_history(const char line[]){
    const char *s = line;
    while (*s == ' ' || *s == '\t'){
        s++;
    }
    if (*s == '\0' || (history_count > 0 && strcmp(history[history_count - 1], line) == 0)){
        return;
    }
    remember(line);
    if (interactive && history_file[0] != '\0'){
        FILE *f = fopen(history_file, "a");
        if (f != NULL){
            fprintf(f, "%s\n", line);
            fclose(f);
        }
    }
}

///Replaces  !!  (last command),  !n  (command n) and  !-n  (n commands ago).
///Prints the expanded line, like Bash. Returns -1 if the entry doesn't exist.
int expand_history(char line[]){
    if (strchr(line, '!') == NULL){
        return 0;
    }
    char out[MAX_LINE];
    size_t o = 0;
    int changed = 0;
    int in_single = 0;

    for (size_t i = 0; line[i] != '\0'; i++){
        char ch = line[i];
        if (ch == '\''){
            in_single = !in_single;                 ///no expansion inside '...'
        }
        if (ch == '!' && !in_single){
            const char *entry = NULL;
            size_t skip = 0;
            if (line[i + 1] == '!'){
                entry = history_count ? history[history_count - 1] : NULL;
                skip = 2;
            }
            else if (isdigit((unsigned char)line[i + 1]) ||
                     (line[i + 1] == '-' && isdigit((unsigned char)line[i + 2]))){
                char *end;
                long n = strtol(&line[i + 1], &end, 10);
                long index = (n > 0) ? n - 1 : history_count + n;
                entry = (index >= 0 && index < history_count) ? history[index] : NULL;
                skip = 1 + (size_t)(end - &line[i + 1]);
            }
            if (skip > 0){
                if (entry == NULL){
                    fprintf(stderr, "s3: %.*s: event not found\n", (int)skip, &line[i]);
                    return -1;
                }
                size_t len = strlen(entry);
                if (o + len >= sizeof(out)){
                    fprintf(stderr, "s3: line too long after history expansion\n");
                    return -1;
                }
                memcpy(out + o, entry, len);
                o += len;
                i += skip - 1;
                changed = 1;
                continue;
            }
        }
        if (o + 1 >= sizeof(out)){
            fprintf(stderr, "s3: line too long after history expansion\n");
            return -1;
        }
        out[o++] = ch;
    }
    out[o] = '\0';
    if (changed){
        snprintf(line, MAX_LINE, "%s", out);
        printf("%s\n", line);
    }
    return 0;
}


/* =====================================================================
 *  Built-in commands
 * ===================================================================== */

void init_lwd(char lwd[]){
    if (getcwd(lwd, MAX_DIR_LEN) == NULL){
        perror("s3: getcwd");
        lwd[0] = '\0';
    }
}

///cd, cd -, cd dir. Returns 0 on success, 1 on failure.
int run_cd(char *args[], int argsc, char lwd[]){
    char *dest;

    ///CASE 1: cd  -> home
    if (argsc == 1){
        dest = getenv("HOME");
        if (dest == NULL){
            fprintf(stderr, "s3: cd: HOME not set\n");
            return 1;
        }
    }
    ///CASE 2: cd aaa bbb
    else if (argsc > 2){
        fprintf(stderr, "s3: cd: too many arguments\n");
        return 1;
    }
    ///CASE 3: cd -   CASE 4: cd aaa
    else{
        dest = (strcmp(args[ARG_1], "-") == 0) ? lwd : args[ARG_1];
    }

    char cwd[MAX_DIR_LEN];
    if (getcwd(cwd, sizeof(cwd)) == NULL){
        perror("s3: cd");
        return 1;
    }
    ///chdir reads dest (which may be lwd) before lwd is overwritten below
    if (chdir(dest) == -1){
        fprintf(stderr, "s3: cd: %s: %s\n", dest, strerror(errno));
        return 1;
    }
    strcpy(lwd, cwd);
    return 0;
}

int is_builtin(const char name[]){
    if (name == NULL){
        return 0;
    }
    for (int i = 0; builtin_names[i] != NULL; i++){
        if (strcmp(builtin_names[i], name) == 0){
            return 1;
        }
    }
    return 0;
}

///exit [n]
static int builtin_exit(Command *cmd){
    int code = (cmd->argsc > 1) ? atoi(cmd->args[ARG_1]) : last_status;
    if (interactive && getpid() == shell_pid && has_stopped_jobs() && !warned_stopped){
        fprintf(stderr, "s3: there are stopped jobs (type exit again to leave)\n");
        warned_stopped = 1;
        return 1;
    }
    exit_shell(code);
    return code;
}

///history          list commands
///history n        list the last n
///history -c       clear
static int builtin_history(Command *cmd){
    if (cmd->argsc > 1 && strcmp(cmd->args[ARG_1], "-c") == 0){
        for (int i = 0; i < history_count; i++){
            free(history[i]);
        }
        history_count = 0;
        if (interactive && history_file[0] != '\0'){
            FILE *f = fopen(history_file, "w");
            if (f) fclose(f);
        }
        return 0;
    }
    int first = 0;
    if (cmd->argsc > 1){
        int n = atoi(cmd->args[ARG_1]);
        if (n > 0 && n < history_count){
            first = history_count - n;
        }
    }
    for (int i = first; i < history_count; i++){
        printf("%5d  %s\n", i + 1, history[i]);
    }
    return 0;
}

///jobs
static int builtin_jobs(void){
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG | (interactive ? WUNTRACED : 0))) > 0){
        update_job_status(pid, status);
    }
    for (int id = 1; id <= MAX_JOBS * 2; id++){        ///in job-number order
        for (int j = 0; j < MAX_JOBS; j++){
            Job *job = &jobs[j];
            if (job->id != id){
                continue;
            }
            const char *state = job->alive == 0 ? "Done" : (job->stopped ? "Stopped" : "Running");
            printf("[%d]  %-22s %s\n", job->id, state, job->text);
            if (job->alive == 0){
                remove_job(job);
            }
            else if (job->stopped){
                job->reported = 1;
            }
        }
    }
    return 0;
}

///fg [%n] and bg [%n]
static int builtin_fg_bg(Command *cmd, int foreground){
    const char *name = cmd->args[ARG_PROGNAME];
    if (getpid() != shell_pid){
        fprintf(stderr, "s3: %s: no job control here\n", name);
        return 1;
    }
    Job *job = find_job(cmd);
    if (job == NULL){
        fprintf(stderr, "s3: %s: no such job\n", name);
        return 1;
    }
    if (foreground){
        printf("%s\n", job->text);
        fflush(stdout);
        foreground_job(job, 1);
        return last_status;
    }
    job->stopped = 0;
    job->reported = 0;
    signal_job(job, SIGCONT);
    printf("[%d]+ %s &\n", job->id, job->text);
    return 0;
}

///export NAME=value ...   (no arguments: list the environment)
static int builtin_export(Command *cmd){
    extern char **environ;
    if (cmd->argsc == 1){
        for (char **e = environ; *e != NULL; e++){
            printf("%s\n", *e);
        }
        return 0;
    }
    int status = 0;
    for (int i = 1; i < cmd->argsc; i++){
        char *eq = strchr(cmd->args[i], '=');
        if (eq == NULL){
            continue;                                   ///"export NAME": nothing to set
        }
        *eq = '\0';
        if (cmd->args[i][0] == '\0' || setenv(cmd->args[i], eq + 1, 1) == -1){
            fprintf(stderr, "s3: export: invalid name\n");
            status = 1;
        }
        *eq = '=';
    }
    return status;
}

///unset NAME ...
static int builtin_unset(Command *cmd){
    for (int i = 1; i < cmd->argsc; i++){
        unsetenv(cmd->args[i]);
    }
    return 0;
}

///prompt FORMAT   set a custom prompt (see expand_prompt for the escapes)
///prompt          back to the default
static int builtin_prompt(Command *cmd){
    prompt_format[0] = '\0';
    size_t len = 0;
    for (int i = 1; i < cmd->argsc; i++){
        if (i > 1){
            prompt_append(prompt_format, &len, " ");
        }
        prompt_append(prompt_format, &len, cmd->args[i]);
    }
    return 0;
}

///Runs a built-in and returns its exit status
int run_builtin(Command *cmd, char lwd[]){
    const char *name = cmd->args[ARG_PROGNAME];
    if (strcmp(name, "cd") == 0)      return run_cd(cmd->args, cmd->argsc, lwd);
    if (strcmp(name, "exit") == 0)    return builtin_exit(cmd);
    if (strcmp(name, "history") == 0) return builtin_history(cmd);
    if (strcmp(name, "jobs") == 0)    return builtin_jobs();
    if (strcmp(name, "fg") == 0)      return builtin_fg_bg(cmd, 1);
    if (strcmp(name, "bg") == 0)      return builtin_fg_bg(cmd, 0);
    if (strcmp(name, "export") == 0)  return builtin_export(cmd);
    if (strcmp(name, "unset") == 0)   return builtin_unset(cmd);
    if (strcmp(name, "prompt") == 0)  return builtin_prompt(cmd);
    return 1;
}
