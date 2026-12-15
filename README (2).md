# Concurrent Multiplayer Tic-Tac-Toe

A terminal-based TCP client-server game written in C for Linux. The server uses a POSIX thread per client and mutexes for the shared matchmaking state, individual games and socket output. Players are paired into independent games. The server is authoritative for all moves and results.

## Build

In the project directory, run `make`. Requires GCC, make and POSIX sockets/threads. No external data files are required.

## Run

In one terminal: `./server 8080`

In each of two additional terminals (same project directory):

`./client 127.0.0.1 8080`

Use the server machine's IP address instead of 127.0.0.1 for a remote client. Use the same port on both programs.

## Client commands

- `NAME Alice` — register a name (use a different name for each player).
- `JOIN` — enter matchmaking or play again after a finished game.
- `CANCEL` — leave the waiting queue.
- `BOARD` — display the current board and turn (during a game).
- `MOVE 5` — choose a square from 1 to 9.
- `QUIT` — disconnect gracefully.

The first waiting player is X and moves first. The second is O. The server checks that it is the player's turn and that the requested square is empty. Both players receive board updates. If a player disconnects during a game, the opponent wins by forfeit. The client uses poll() to handle keyboard input and incoming messages without waiting for the user to type.

## Demo / manual testing

1. Start the server and connect two clients. Register both and JOIN.
2. X plays 1, O plays 4, X plays 2, O plays 5, X plays 3. X wins.
3. Connect two more clients and JOIN them while another game is active to demonstrate independent matches.
4. Try moving out of turn, choosing 10, or selecting an occupied square.
5. For a draw, play squares in this order: 1, 2, 3, 5, 4, 6, 8, 7, 9 (alternating X and O).
6. Test CANCEL while waiting and QUIT during a match; the opponent should receive the forfeit message.

Use Ctrl+C to stop the server when finished. Run `make clean` to remove compiled binaries.
