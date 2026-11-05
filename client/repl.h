#ifndef CLIENT_REPL_H
#define CLIENT_REPL_H

#include <stdbool.h>

void client_repl_install_signals(void);

/* Runs the interactive prompt + async event loop on sockfd.
 * Sets *out_quit = true if the user typed 'exit'/'quit' or Ctrl+D (EOF);
 * returns -1 if the scheduler socket dropped so main() can reconnect. */
int client_run_repl(int sockfd, bool *out_quit);

#endif /* CLIENT_REPL_H */