#include "s3.h"

char *shell_path = NULL;

int main(int argc, char *argv[]){
    ///Resolve our own absolute path once, before any cd can happen.
    char new_path[PATH_MAX];
    if (realpath(argv[0], new_path) != NULL){
        shell_path = new_path;
    }
    else{
        shell_path = argv[0];
    }

    char line[MAX_LINE];
    char lwd[MAX_DIR_LEN];
    init_lwd(lwd);
    init_shell(argc);   ///job control, signals and history (only if we're on a terminal)

    ///CASE: subshell
    if (argc > 1) {
        strncpy(line, argv[1], MAX_LINE - 1);
        line[MAX_LINE - 1] = '\0';
        run_line(line, lwd);
        return last_status;
    }

    ///CASE: parent shell
    while (1) {
        check_background_jobs();          ///report jobs that finished while we waited
        read_command_line(line, lwd);
        if (expand_history(line) == -1){  ///!! or !n that doesn't exist
            continue;
        }
        add_history(line);
        run_line(line, lwd);
    }

    return 0;
}
