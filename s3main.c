#include "s3.h"

int main(int argc, char *argv[]){

    ///Stores the command line input
    char line[MAX_LINE];

    ///The last (previous) working directory 
    char lwd[MAX_PROMPT_LEN-6]; 

    init_lwd(lwd);///Implement this function: initializes lwd with the cwd (using getcwd)

    //Stores pointers to command arguments.
    ///The first element of the array is the command name.
    char *args[MAX_ARGS];

    ///an array that stores commands if pipes or batches used
    ///if both used, batch function creates another array for pipe commands
    char *commands[MAX_CMDS];

    ///Stores the number of arguments
    int argsc;

    ///Stores the number of commands in batch or pipe
    ///if both used, batch uses another int for pipe commands no
    int cmdsc;

    while (1) {

        read_command_line(line, lwd); ///Notice the additional parameter (required for prompt construction)

        if(is_batched_commands(line)){
            cmdsc = split_batches(line, commands);
            launch_program_batched(commands, cmdsc, lwd);
        }
        else if(is_cd(line)){///Implement this function
            parse_command(line, args, &argsc);
            run_cd(args, argsc, lwd); ///Implement this function
        }
        else if(command_with_pipes(line)){
            cmdsc = split_pipe(line, commands);
            launch_program_with_pipes(commands, cmdsc);
            ///reaping in launch program
        }
        else if(command_with_redirection(line)){
            ///Command with redirection
           parse_command(line, args, &argsc);
           launch_program_with_redirection(args, argsc);
           reap();
       }
       else ///Basic command
       {
           parse_command(line, args, &argsc);
           launch_program(args, argsc);
           reap();
       }
    }

    return 0;
}
