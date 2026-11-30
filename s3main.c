#include "s3.h"

char *shell_path = NULL;                     

int main(int argc, char *argv[]){
    char new_path[MAX_PROMPT_LEN-6];
    if (realpath(argv[0], new_path) != NULL){
        shell_path = new_path;
    }
    else{
        shell_path = argv[0]; 
        shell_path = argv[0];
    }

    char line[MAX_LINE];
    char lwd[MAX_PROMPT_LEN-6];
    init_lwd(lwd);

    ///CASE: subshell
    if (argc > 1) {                    
        strncpy(line, argv[1], MAX_LINE - 1);
        line[MAX_LINE - 1] = '\0';
        run_line(line, lwd);
        return 0;
    }

    ///CASE: Parent shell
    while (1) {                        
        read_command_line(line, lwd);
        run_line(line, lwd);
    }

    return 0;
}